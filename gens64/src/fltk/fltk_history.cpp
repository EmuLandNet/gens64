// gens64: File > History (24.12, docs/cd-modes.md): one list of the games opened — ROMs and Sega CD images
// (Load Content) and ROM + CD pairs (Open ROM + CD), the latest first. The menu
// shows the first HISTORY_MENU; netplay finds the host's game among all of them by its id (the MD5 of
// Netplay_Game_Id, with the size and time of the files: a file changed since is not trusted).
// gens.cfg: [History] 1..HISTORY_MAX = kind <TAB> id <TAB> size <TAB> time <TAB> file, a pair adds
// <TAB> size <TAB> time <TAB> image <TAB> cartridge <TAB> 32X [<TAB> CD add-on, 25.12]. The old lists ([General] Rom N of
// Gens.exe, [ROM MD5]) are not read nor written.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <sys/stat.h>

#include <FL/Fl.H>
#include <FL/fl_utf8.h>

#include "fltk_gui.h"
#include "gens.h"
#include "Rom.h"
#include "Mem_M68k.h"
#include "vdp_io.h"
#include "core_config.h"
#include "megasd_cd.h"

static std::vector<History_Entry> hist;	// the latest first
static int next_cart = 1, next_x32 = 0, next_addon = 0;	// the dialog's choice for the pair opened next

static bool file_sig(const std::string &path, long long &size, long long &mtime)
{
	std::string f = path.substr(0, path.find('|'));	// an archive: archive|file
	struct stat st;
	if (f.empty() || fl_stat(f.c_str(), &st))
		return false;
	size = (long long) st.st_size;
	mtime = (long long) st.st_mtime;
	return true;
}

static bool same_files(const History_Entry &e)
{
	long long s, t;
	if (!file_sig(e.path, s, t) || s != e.size || t != e.mtime)
		return false;
	if (e.kind == 'P' && (!file_sig(e.cd, s, t) || s != e.size2 || t != e.mtime2))
		return false;
	return true;
}

static bool exists(const History_Entry &e)
{
	long long s, t;
	return file_sig(e.path, s, t) && (e.kind != 'P' || file_sig(e.cd, s, t));
}

void History_Pair_Options(int cart, int x32, int addon)
{
	next_cart = cart;
	next_x32 = x32;
	next_addon = addon;
}

void History_Add_Current(void)
{
	if (!Game)
		return;
	History_Entry e;
	if (SegaCD_Mode1 || MegaSD_CD_On)	// 25.12: a cartridge with the MegaSD's disc too
	{
		e.kind = 'P';
		e.path = Mode1_Rom;
		e.cd = Mode1_Iso;
		e.cart = next_cart;
		e.x32 = next_x32;
		e.addon = next_addon;
		if (!file_sig(e.cd, e.size2, e.mtime2))
			return;
	}
	else if (CD32X_RamCart)
	{
		// 25.12: a disc with the 32X RAM cartridge: a pair of the image with itself ("(+RAM)")
		e.kind = 'P';
		e.path = e.cd = Recent_Rom[0];
		e.cart = 2;
		e.x32 = 1;
		if (!file_sig(e.cd, e.size2, e.mtime2))
			return;
	}
	else
	{
		e.kind = SegaCD_Started ? 'C' : 'R';
		e.path = Recent_Rom[0];	// Pre_Load_Rom put it first
	}
	next_cart = 1;
	next_x32 = 0;
	next_addon = 0;
	if (!file_sig(e.path, e.size, e.mtime))
		return;
	e.md5 = Netplay_Game_Id();
	for (size_t i = 0; i < hist.size(); i++)
		if (hist[i].kind == e.kind && hist[i].path == e.path && hist[i].cd == e.cd)
		{
			hist.erase(hist.begin() + i);
			break;
		}
	hist.insert(hist.begin(), e);
	if (hist.size() > HISTORY_MAX)
		hist.resize(HISTORY_MAX);
}

int History_Count(void) { return (int) hist.size(); }
const History_Entry &History_Get(int i) { return hist[i]; }

// the labels (24.12): the file the game boots from (a pair of mode 1: the ROM); a pair adds "(+CD)",
// or the name of its disc if the same ROM is there with other discs too, "(+RAM)" the RAM cartridge.
// The menu's labels that are the same: not cut, then with the folder, then numbered (Fl_Menu_::add
// would merge them)
static std::string boot_file(const History_Entry &e) { return e.kind == 'P' && e.cart != 1 ? e.cd : e.path; }

static std::string label_of(int i, int level)
{
	const History_Entry &e = hist[i];
	std::string f = boot_file(e), l = Gui_History_Label(f.c_str(), level >= 1);
	if (e.kind == 'P')
	{
		if (e.cart == 2)
			l += " (+RAM)";
		else if (e.cart == 1)
		{
			bool others = false;
			for (auto &o : hist)
				if (&o != &e && o.kind == 'P' && o.cart == 1 && o.path == e.path && o.cd != e.cd)
					others = true;
			l += others ? " (+" + Gui_History_Label(e.cd.c_str(), level >= 1) + ")" : std::string(" (+CD)");
		}
	}
	if (level >= 2)
	{
		std::string d = f.substr(0, f.find('|'));
		size_t s = d.find_last_of("/\\");
		d = s == std::string::npos ? "" : d.substr(0, s);
		s = d.find_last_of("/\\");
		if (s != std::string::npos)
			d = d.substr(s + 1);
		if (!d.empty())
			l += " (" + d + ")";
	}
	return l;
}

static std::vector<std::string> labels_of(int n)
{
	std::vector<std::string> v(n);
	std::vector<int> level(n, 0);
	for (int i = 0; i < n; i++)
		v[i] = label_of(i, 0);
	for (int pass = 1; pass <= 3; pass++)
	{
		bool same = false;
		std::vector<bool> dup(n, false);
		for (int i = 0; i < n; i++)
			for (int j = i + 1; j < n; j++)
				if (v[i] == v[j])
					dup[i] = dup[j] = same = true;
		if (!same)
			break;
		int k = 1;
		for (int i = 0; i < n; i++)
			if (dup[i])
			{
				if (pass < 3)
					v[i] = label_of(i, pass);
				else if (k++ > 1)
					v[i] += " (" + std::to_string(k - 1) + ")";
			}
	}
	return v;
}

std::string History_Label(int i)
{
	int n = (int) hist.size() < HISTORY_MENU ? (int) hist.size() : HISTORY_MENU;
	if (i < n)
		return labels_of(n)[i];
	return label_of(i, 0);
}

static bool remove_at(size_t i)
{
	if (i >= hist.size())
		return false;
	hist.erase(hist.begin() + i);
	return true;
}

bool History_Remove(const char *path)
{
	bool r = false;
	for (size_t i = 0; i < hist.size(); )
		if (hist[i].path == path || hist[i].cd == path)
			r |= remove_at(i);
		else
			i++;
	return r;
}

bool History_Prune(void)
{
	bool r = false;
	for (size_t i = 0; i < hist.size(); )
		if (!exists(hist[i]))
			r |= remove_at(i);
		else
			i++;
	return r;
}

void History_Clear(void) { hist.clear(); }

void History_Open(int i)
{
	if (i < 0 || i >= (int) hist.size())
		return;
	History_Entry e = hist[i];	// opening reorders the list
	if (e.kind == 'P')
		Gui_Open_Rom_CD_Pair(e.path.c_str(), e.cd.c_str(), e.cart, e.x32, e.addon);
	else
		Gui_Open_Rom(e.path.c_str());
}

std::string History_Path_For_Id(const std::string &md5)
{
	for (auto &e : hist)
		if (e.kind != 'P' && e.md5 == md5 && same_files(e))
			return e.path;
	return "";
}

bool History_Is_Id(int i, const std::string &md5)
{
	return i >= 0 && i < (int) hist.size() && hist[i].md5 == md5 && same_files(hist[i]);
}

// [History]: fields split by TAB
static std::vector<std::string> split(const char *v)
{
	std::vector<std::string> f;
	std::string s = v;
	size_t a = 0;
	for (;;)
	{
		size_t b = s.find('\t', a);
		f.push_back(s.substr(a, b == std::string::npos ? b : b - a));
		if (b == std::string::npos)
			break;
		a = b + 1;
	}
	return f;
}

void History_Load_Config(void)
{
	hist.clear();
	for (int i = 1; i <= HISTORY_MAX; i++)
	{
		char key[16], v[4200];
		sprintf(key, "%d", i);
		Ini_Get_String("History", key, "", v, sizeof(v));
		if (!v[0])
			break;
		std::vector<std::string> f = split(v);
		if (f.size() < 5 || f[0].size() != 1 || f[4].empty())
			continue;
		History_Entry e;
		e.kind = f[0][0];
		e.md5 = f[1];
		e.size = atoll(f[2].c_str());
		e.mtime = atoll(f[3].c_str());
		e.path = f[4];
		if (e.kind == 'P')
		{
			if (f.size() < 10 || f[7].empty())
				continue;
			e.size2 = atoll(f[5].c_str());
			e.mtime2 = atoll(f[6].c_str());
			e.cd = f[7];
			e.cart = atoi(f[8].c_str());
			e.x32 = atoi(f[9].c_str());
			e.addon = f.size() > 10 ? atoi(f[10].c_str()) : 0;
		}
		else if (e.kind != 'R' && e.kind != 'C')
			continue;
		hist.push_back(e);
	}
}

void History_Save_Config(void (*set)(const char *section, const char *key, const char *value))
{
	for (int i = 0; i < HISTORY_MAX; i++)
	{
		char key[16];
		sprintf(key, "%d", i + 1);
		std::string v;
		if (i < (int) hist.size())
		{
			const History_Entry &e = hist[i];
			v = std::string(1, e.kind) + "\t" + e.md5 + "\t" + std::to_string(e.size) + "\t" + std::to_string(e.mtime) + "\t" + e.path;
			if (e.kind == 'P')
				v += "\t" + std::to_string(e.size2) + "\t" + std::to_string(e.mtime2) + "\t" + e.cd + "\t" +
					std::to_string(e.cart) + "\t" + std::to_string(e.x32) + (e.addon ? "\t" + std::to_string(e.addon) : std::string());
		}
		else
		{
			char old[8];
			Ini_Get_String("History", key, "", old, sizeof(old));
			if (!old[0])
				break;	// nothing more in gens.cfg
		}
		set("History", key, v.c_str());
	}
}
