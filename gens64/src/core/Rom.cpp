#include "core_host.h"	// gens64: no Windows API in the core
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <io.h>
#include <fcntl.h>
#include "Rom.h"
#include "gens.h"
#include "ggenie.h"
#include "cpu_68k.h"
#include "cd_sys.h"
#include "mem_M68K.h"
#include "mem_SH2.h"
#include "vdp_io.h"
#include "save.h"
#include "misc.h"
#include "unzip.h"
#include "cd_file.h"
#include "luascript.h"
#include <assert.h>
#include "yx5200.h"
#include "flash_cfi.h"
#include "svp.h"
#include "sfteam.h"
#include "paprium.h"
#include "core_state.h"	// gens64: instead of the interface headers
#include "megasd_cd.h"	// gens64 (25.12): the MegaSD's CD audio
#include "cd_file.h"


int File_Type_Index;
Rom *My_Rom = NULL;
char Rom_Name[512];
char Rom_Dir[1024];
char IPS_Dir[1024];
char Recent_Rom[MAX_RECENT_ROMS][1024];
char US_CD_Bios[1024];
char EU_CD_Bios[1024];
char JA_CD_Bios[1024];
char _32X_Genesis_Bios[1024];
char _32X_Master_Bios[1024];
char _32X_Slave_Bios[1024];
char Genesis_Bios[1024];
extern "C" { char Paprium_Firmware[1024]; int Paprium_Use_Firmware = 1;
	unsigned int Datenmeister_Enable = 1; unsigned short DatenmeisterVol = 256; }	// 27.12: Sound > Datenmeister	// gens64 (27.12): paprium.h

// gens64 (27.12): the Little-Man Firmware for Paprium (paprium_lm.c): the file chosen, else little_man_firmware.bin
// (any letter case) in the folder chosen, beside the ROM, inside the ROM's archive, in the BIOS folder of the
// program; path = the file to read, cache_dir = the folder for the sound bank image (beside the firmware, or the
// ROM's folder when it came from an archive). A file found in a folder becomes the setting, as the other BIOS files.
#ifndef _WIN32
#include <dirent.h>	// (Windows: the file system ignores the letter case)
#endif
#include <sys/stat.h>
static bool fw_is_file(const char *p)
{
	struct stat st;
	return p[0] && stat(p, &st) == 0 && S_ISREG(st.st_mode);
}
static bool fw_in_folder(const char *dir, char *path, size_t n)
{
#ifdef _WIN32
	size_t l = strlen(dir);
	if (!l)
		return false;
	snprintf(path, n, "%s%slittle_man_firmware.bin", dir, (dir[l - 1] != '/' && dir[l - 1] != '\\') ? "/" : "");
	return fw_is_file(path);
#else
	DIR *d;
	struct dirent *e;
	bool found = false;
	if (!dir[0])
		return false;
	d = opendir(dir);
	if (!d)
		return false;
	while (!found && (e = readdir(d)) != NULL)
		if (!strcasecmp(e->d_name, "little_man_firmware.bin"))
		{
			size_t l = strlen(dir);
			snprintf(path, n, "%s%s%s", dir, (l && dir[l - 1] != '/' && dir[l - 1] != '\\') ? "/" : "", e->d_name);
			found = fw_is_file(path);
		}
	closedir(d);
	return found;
#endif
}
static void fw_dir_of(const char *file, char *dir, size_t n)
{
	const char *s = strrchr(file, '/'), *t = strrchr(file, '\\');
	if (t > s)
		s = t;
	snprintf(dir, n, "%.*s", s ? (int)(s - file + 1) : 0, file);
}
extern "C" int Paprium_Find_Firmware(char *path, char *cache_dir, int n)
{
	char rom_dir[1024], archive[1024], *bar;
	path[0] = cache_dir[0] = 0;
	snprintf(archive, sizeof(archive), "%s", Rom_Logical_Name);
	bar = strchr(archive, '|');
	if (bar)
		*bar = 0;
	fw_dir_of(archive, rom_dir, sizeof(rom_dir));
	if (fw_is_file(Paprium_Firmware))
	{
		snprintf(path, n, "%s", Paprium_Firmware);
		fw_dir_of(path, cache_dir, n);
		return 1;
	}
	{
		char bios[1100];
		const char *dirs[3] = { Paprium_Firmware, rom_dir, bios };
		snprintf(bios, sizeof(bios), "%sbios/", Gens_Path);
		for (int i = 0; i < 3; i++)
			if (fw_in_folder(dirs[i], path, n))
			{
				fw_dir_of(path, cache_dir, n);
				// remembered (gens.cfg); 28.12: inside the folder of gens.cfg relative (a portable folder moves whole)
				size_t gl = strlen(Gens_Path);
				snprintf(Paprium_Firmware, sizeof(Paprium_Firmware), "%s",
					(gl && !strncmp(path, Gens_Path, gl)) ? path + gl : path);
				return 1;
			}
	}
	if (bar && Core_Obtain_Archive_Member(Rom_Logical_Name, "little_man_firmware.bin", path, "paprium"))
	{
		snprintf(cache_dir, n, "%s", rom_dir);
		return 2;	// a temporary file: read it, then Core_Release_Temp_Files("paprium", NULL)
	}
	path[0] = 0;
	return 0;
}


void Get_Name_From_Path(char *Full_Path, char *Name)
{
	int i = 0;

	i = strlen(Full_Path) - 1;

	while ((i >= 0) && (Full_Path[i] != '\\') && (Full_Path[i] != '/') && (Full_Path[i] != '|')) i--;

	if (i <= 0)
	{
		Name[0] = 0;
	}
	else
	{
		strcpy(Name, &Full_Path[++i]);
	}
}


void Get_Dir_From_Path(char *Full_Path, char *Dir)
{
	int i = 0;

	i = strlen(Full_Path) - 1;

	while ((i >= 0) && (Full_Path[i] != '\\') && (Full_Path[i] != '/') /*&& (Full_Path[i] != '|')*/) i--;

	if (i <= 0)
	{
		Dir[0] = 0;
	}
	else
	{
		strncpy(Dir, Full_Path, ++i);
		Dir[i] = 0;
	}
}


void Update_Recent_Rom(const char *Path)
{
	int i;
	for(i = 0; i < MAX_RECENT_ROMS; i++)
	{
		if (!(stricmp(Recent_Rom[i], Path)))	// gens64: Windows names ignore case
		{
			// move recent item to the top of the list
			if(i == 0)
				return;
			char temp [1024];
			strcpy(temp, Recent_Rom[i]);
			int j;
			for(j = i; j > 0; j--)
				strcpy(Recent_Rom[j], Recent_Rom[j-1]);
			strcpy(Recent_Rom[0], temp);
			return;
		}
	}

	for(i = MAX_RECENT_ROMS-1; i > 0; i--)
		strcpy(Recent_Rom[i], Recent_Rom[i - 1]);

	strcpy(Recent_Rom[0], Path);
}


void Update_Rom_Dir(char *Path)
{
	Get_Dir_From_Path(Path, Rom_Dir);
}


// gens64: the name of the files of the game (SRAM, BRAM, states, patches): the file name without the
// extension. Gens cut it at the first dot ("Doom (v3.3a).32x" -> "Doom (v3"); now at the last one,
// when what follows looks like an extension (no space, at most 5 characters). Rom_Name_Old keeps the
// old cut when it differs, for the files saved by the old versions (Rom_File_Name)
char Rom_Name_Old[512];
char Rom_Logical_Name[1024];	// gens64: the ROM / image as opened ("dir/games.zip|Sonic.bin"): the files beside it

void Update_Rom_Name(char *Name)
{
	if(Name == Rom_Name) // do nothing if pointers are the same
		return;

	int leng = (int) strlen(Name) - 1;

	while ((leng >= 0) && (Name[leng] != '\\')&& (Name[leng] != '/')&& (Name[leng] != '|')) leng--;

	const char *base = Name + leng + 1;
	size_t n = strlen(base);
	const char *dot = strrchr(base, '.');
	if (dot && dot > base && strlen(dot) <= 6 && !strchr(dot, ' '))
		n = dot - base;
	if (n > sizeof(Rom_Name) - 1)
		n = sizeof(Rom_Name) - 1;
	memcpy(Rom_Name, base, n);
	Rom_Name[n] = 0;

	// the cut of the old versions
	size_t o = strcspn(base, ".");
	if (o > sizeof(Rom_Name_Old) - 1)
		o = sizeof(Rom_Name_Old) - 1;
	memcpy(Rom_Name_Old, base, o);
	Rom_Name_Old[o] = 0;
	if (!strcmp(Rom_Name_Old, Rom_Name))
		Rom_Name_Old[0] = 0;
}

// gens64: dir + the name of the game + ext; the old name (Rom_Name_Old) when only a file with it exists,
// so the saves of the old versions are found and kept being used
void Rom_File_Name(char *out, size_t size, const char *dir, const char *ext)
{
	snprintf(out, size, "%s%s%s", dir, Rom_Name, ext);
	if (!Rom_Name_Old[0])
		return;
	FILE *f = fopen(out, "rb");
	if (f)
	{
		fclose(f);
		return;
	}
	char old[2048];
	snprintf(old, sizeof(old), "%s%s%s", dir, Rom_Name_Old, ext);
	f = fopen(old, "rb");
	if (!f)
		return;
	fclose(f);
	snprintf(out, size, "%s", old);
}


// gens64 (20.12): the name of the files of a Sega CD game is that of its image (as cartridges and
// Genesis Plus GX), not the title in the header of the disc any more (Gens named the disc in a real
// drive, which had no file name): Set_CD_Image_Name at Init_SegaCD; the header title stays in
// CD_Title (the window title) and in Rom_Name_Old (the files of the old versions are found:
// Rom_File_Name). Without a disc (Boot Sega CD): "Sega CD BIOS". A disc changed through the tray keeps
// the name of the first one: the Backup RAM of a game on several discs stays the same.
char CD_Title[64];
static char cd_image_name[512];
static int cd_no_disc;

void Set_CD_Image_Name(const char *name)
{
	cd_no_disc = !(name && *name);
	if (cd_no_disc)
		Rom_Logical_Name[0] = 0;	// no disc: nothing beside it
	snprintf(cd_image_name, sizeof(cd_image_name), "%s", cd_no_disc ? "Sega CD BIOS" : name);
}

void Update_CD_Rom_Name(char *Name)
{
	int i, j;

	Rom_Name_Old[0] = 0;

	memcpy(Rom_Name, Name, 48);

	for(i = 0; i < 48; i++)
	{
		if ((Rom_Name[i] >= '0') && (Rom_Name[i] <= '9')) continue;
		if (Rom_Name[i] == ' ') continue;
		if ((Rom_Name[i] >= 'A') && (Rom_Name[i] <= 'Z')) continue;
		if ((Rom_Name[i] >= 'a') && (Rom_Name[i] <= 'z')) continue;
		Rom_Name[i] = ' ';
	}

	for(i = 0; i < 48; i++)
	{
		if (Rom_Name[i] != ' ') i = 100;
	}

	int blank = i < 100;	// gens64: no title in the header (a music CD)
	if (i < 100) strcpy(Rom_Name, "no name");

	for(i = 47, j = 48; i >= 0; i--, j--)
	{
		if (Rom_Name[i] != ' ') i = -1;
	}

	Rom_Name[j + 1] = 0;

	snprintf(CD_Title, sizeof(CD_Title), "%s", cd_no_disc ? "Sega CD BIOS" : Rom_Name);
	if (cd_image_name[0])
	{
		snprintf(Rom_Name_Old, sizeof(Rom_Name_Old), "%s", CD_Title);
		snprintf(Rom_Name, sizeof(Rom_Name), "%s", cd_image_name);
		if (!strcmp(Rom_Name_Old, Rom_Name))
			Rom_Name_Old[0] = 0;
		if (blank && !cd_no_disc)
			snprintf(CD_Title, sizeof(CD_Title), "%s", cd_image_name);	// gens64 (25.12): the window title by the image ("no name" kept for the old files)
	}
}


/* gens64 (25.12): a .cue, .iso or .chd that is not recognised (a music CD, a plain ISO 9660, a cue whose data
   file is missing) is a disc for the Sega CD: Load Content starts the BIOS with it (a music CD: its CD
   player); the user chose a disc image. */
int Detect_Format(char *FileName)
{
	int r = Detect_Format_Raw(FileName);
	if (r != SEGACD_IMAGE && r != SEGACD_IMAGE + 1 && r != COMPRESSED_IMAGE)
	{
		const char *name = strrchr(FileName, '|') ? strrchr(FileName, '|') + 1 : FileName;
		const char *dot = strrchr(name, '.');
		char path[1024];
		FILE *f;
		snprintf(path, sizeof(path), "%s", FileName);
		if (strchr(path, '|'))
			*strchr(path, '|') = 0;
		if (dot && (!stricmp(dot, ".cue") || !stricmp(dot, ".iso") || !stricmp(dot, ".chd")) && (f = fopen(path, "rb")) != NULL)
		{
			fclose(f);
			return SEGACD_IMAGE;
		}
	}
	return r;
}

int Detect_Format_Raw(char *FileName)
{
	int i;
	
	char Name [1024];
	strncpy(Name, FileName, 1024);
	Name[1023] = '\0';
	char* bar = strchr(Name, '|');
	if(bar)
		*bar = '\0';

	Core_Chdir(Gens_Path);


	if (strlen(Name) > 3 && (!stricmp("CUE", &Name[strlen(Name) - 3])))
	{
		char isoname [1024];
		isoname[0] = 0;
		Get_CUE_ISO_Filename(isoname, 1024, Name);
		if(isoname[0] && !(strlen(isoname) > 3 && (!stricmp("CUE", &isoname[strlen(isoname) - 3]))))
			return Detect_Format_Raw(isoname);
	}

	{
		if(Core_File_Is_Archive(Name))	// gens64: ArchiveFile(Name).IsCompressed() (interface)
		{
			// we could find out exactly what type the ROM inside the archive is,
			// but that potentially involves decompressing many megabytes of data,
			// which would be bad because Detect_Format gets called very often.
			// if a completely accurate result is needed, use Core_Obtain_File() before calling Detect_Format().

			// guess based on filename/extension
			const char* dot = strrchr(FileName, '.');
			const char* fname = FileName;
			if(strrchr(fname, '\\')) fname = strrchr(fname, '\\') + 1;
			if(strrchr(fname, '/')) fname = strrchr(fname, '/') + 1;
			if(strrchr(fname, '|')) fname = strrchr(fname, '|') + 1;
			if(dot && (!stricmp(dot, ".cue") || !stricmp(dot, ".iso") || !stricmp(dot, ".raw")))
				return SEGACD_IMAGE;
			if(dot && (!stricmp(dot, ".smd") || !stricmp(dot, ".gen") || !stricmp(dot, ".md")))
				return GENESIS_ROM;
			if((dot && !stricmp(dot, ".32x")) || strstr(fname, "32x") || strstr(fname, "32X"))
				return _32X_ROM;
			if(dot && (!stricmp(dot, ".bin")))
				return GENESIS_ROM;

			return COMPRESSED_IMAGE;
		}
	}

	char buf [1024] = {0};
	{
		FILE *f = *Name ? fopen(Name, "rb") : NULL;
		if (f == NULL) return -1;
		fread(buf, 1, 1024, f);
		fclose(f);
	}

	if (!memcmp("MComprHD", &buf[0x00], 8)) return SEGACD_IMAGE;		// gens64: CHD image (Sega CD; cd_chd.c)
	if (!strnicmp("SEGADISCSYSTEM", &buf[0x00], 14)) return SEGACD_IMAGE;		// Sega CD (ISO)
	if (!strnicmp("SEGADISCSYSTEM", &buf[0x10], 14)) return SEGACD_IMAGE + 1;	// Sega CD (BIN)

	i = 0;
	
	if (strnicmp("SEGA", &buf[0x100], 4))
	{
		// Maybe interleaved

		if (!strnicmp("EA", &buf[0x200 + (0x100 / 2)], 2)) i = 1;
		if ((buf[0x08] == 0xAA) && (buf[0x09] == 0xBB) && (buf[0x0A] == 0x06)) i = 1;
	}

	if (i)		// interleaved
	{
		if ((!strnicmp("32X", &Name[strlen(Name) - 3], 3)) && (buf[0x200 / 2] == 0x4E)) return _32X_ROM + 1;
		if (!strnicmp("3X", &buf[0x200 + (0x105 / 2)], 2)) return _32X_ROM + 1;
	}
	else
	{
		if ((!strnicmp("32X", &Name[strlen(Name) - 3], 3)) && (buf[0x200] == 0x4E)) return _32X_ROM;
		if (!strnicmp("32X", &buf[0x105], 3)) return _32X_ROM;
	}

	return GENESIS_ROM + i;
}


void De_Interleave(void)
{
	unsigned char buf[16384];
	unsigned char *Src;
	int i, j, Nb_Blocks, ptr;

	Src = &Rom_Data[0x200];

	Rom_Size -= 512;

	Nb_Blocks = Rom_Size / 16384;

	for(ptr = 0, i = 0; i < Nb_Blocks; i++, ptr += 16384)
	{
		memcpy(buf, &Src[ptr], 16384);

		for(j = 0; j < 8192; j++)
		{
			Rom_Data[ptr + (j << 1) + 1] = buf[j];
			Rom_Data[ptr + (j << 1)] = buf[j + 8192];
		}
	}
}


void Fill_Infos(void)
{
	int i;
	
	// Finally we do the IPS patch here, we can have the translated game name
	
	IPS_Patching();

	for(i = 0; i < 16; i++)
		My_Rom->Console_Name[i] = Rom_Data[i + 256];

	for(i = 0; i < 16; i++)
		My_Rom->Copyright[i] = Rom_Data[i + 272];

	for(i = 0; i < 48; i++)
		My_Rom->Rom_Name[i] = Rom_Data[i + 288];

	for(i = 0; i < 48; i++)
		My_Rom->Rom_Name_W[i] = Rom_Data[i + 336];

	My_Rom->Type[0] = Rom_Data[384];
	My_Rom->Type[1] = Rom_Data[385];

	for(i = 0; i < 12; i++)
		My_Rom->Version[i] = Rom_Data[i + 386];

	My_Rom->Checksum = (Rom_Data[398] << 8) | Rom_Data[399];

	for(i = 0; i < 16; i++)
		My_Rom->IO_Support[i] = Rom_Data[i + 400];

	My_Rom->Rom_Start_Address = Rom_Data[416] << 24;
	My_Rom->Rom_Start_Address |= Rom_Data[417] << 16;
	My_Rom->Rom_Start_Address |= Rom_Data[418] << 8;
	My_Rom->Rom_Start_Address |= Rom_Data[419];

	My_Rom->Rom_End_Address = Rom_Data[420] << 24;
	My_Rom->Rom_End_Address |= Rom_Data[421] << 16;
	My_Rom->Rom_End_Address |= Rom_Data[422] << 8;
	My_Rom->Rom_End_Address |= Rom_Data[423];

	My_Rom->R_Size = My_Rom->Rom_End_Address - My_Rom->Rom_Start_Address + 1;

	for(i = 0; i < 12; i++)
		My_Rom->Ram_Infos[i] = Rom_Data[i + 424];

	My_Rom->Ram_Start_Address = Rom_Data[436] << 24;
	My_Rom->Ram_Start_Address |= Rom_Data[437] << 16;
	My_Rom->Ram_Start_Address |= Rom_Data[438] << 8;
	My_Rom->Ram_Start_Address |= Rom_Data[439];

	My_Rom->Ram_End_Address = Rom_Data[440] << 24;
	My_Rom->Ram_End_Address |= Rom_Data[441] << 16;
	My_Rom->Ram_End_Address |= Rom_Data[442] << 8;
	My_Rom->Ram_End_Address |= Rom_Data[443];

	for(i = 0; i < 12; i++)
		My_Rom->Modem_Infos[i] = Rom_Data[i + 444];

	for(i = 0; i < 40; i++)
		My_Rom->Description[i] = Rom_Data[i + 456];

	for(i = 0; i < 3; i++)
		My_Rom->Countries[i] = Rom_Data[i + 496];

	My_Rom->Console_Name[16] = 0;
	My_Rom->Copyright[16] = 0;
	My_Rom->Rom_Name[48] = 0;
	My_Rom->Rom_Name_W[48] = 0;
	My_Rom->Type[2] = 0;
	My_Rom->Version[12] = 0;
	My_Rom->IO_Support[12] = 0;
	My_Rom->Ram_Infos[12] = 0;
	My_Rom->Modem_Infos[12] = 0;
	My_Rom->Description[40] = 0;
	My_Rom->Countries[3] = 0;
}



// some extensions that might commonly be near ROM files that almost certainly aren't ROM files.
static const char* s_nonRomExtensions [] = {"txt", "nfo", "htm", "html", "jpg", "jpeg", "png", "bmp", "gif", "mp3", "wav", "lnk", "exe", "bat", "gmv", "gm2", "lua", "luasav", "sav", "srm", "brm", "cfg", "wch", "gs*"};
// question: why use exclusion instead of inclusion?
// answer: because filename extensions aren't that reliable.
// if it's one of these extensions then it's probably safe to assume it's not a ROM (and doing so makes things simpler and more convenient for the user),
// but if it isn't one of these then it's best to ask the user or check the file contents,
// in case it's a valid ROM or a valid ROM-containing archive with an unknown extension.



int Pre_Load_Rom(void *hWnd, const char *NameTemp)
{
	return Open_Rom(NameTemp, 0);
}

// gens64: loading a ROM, CD image or archive by name (Pre_Load_Rom; Get_Rom after the Open ROM dialog,
// win32_rom.cpp). type_index: the dialog's file type (1-based; 2..4 = Genesis / 32X / Sega CD force the
// system), 0 = from the file.
int Open_Rom(const char *NameTemp, int type_index)
{
	char Name [1024];
	strncpy(Name, NameTemp, 1024);

	int sys;

	Core_Chdir(Gens_Path);

	char LogicalName[1024], PhysicalName[1024];
	if(!Core_Obtain_File(Name, LogicalName, PhysicalName, "rom", s_nonRomExtensions, sizeof(s_nonRomExtensions)/sizeof(*s_nonRomExtensions)))
		return 0;

	Free_Rom(Game);
	Core_Release_Temp_Files("rom", PhysicalName); // delete the old temporary file if any

	sys = Detect_Format(PhysicalName);

	if (sys < 1) return -1;

	if (type_index)
	{
		File_Type_Index = type_index;

		if ((File_Type_Index > 1) && (File_Type_Index < 5))
		{
			sys &= 1;
			sys |= (File_Type_Index - 1) << 1;
		}
	}

	Update_Recent_Rom(LogicalName);
	Update_Rom_Dir(LogicalName);
	snprintf(Rom_Logical_Name, sizeof(Rom_Logical_Name), "%s", LogicalName);	// gens64: files beside the ROM
	Update_Rom_Name(LogicalName);

	if ((sys >> 1) < 3)		// Have to load a rom
	{
		Game = Load_Rom(NULL, PhysicalName, sys & 1);
		Core_Release_Temp_Files("rom", NULL); // delete the temp file right away since it's fully in memory now
	}

	switch (sys >> 1)
	{
		default:
		case 1:		// Genesis rom
			if (Game) Genesis_Started = Init_Genesis(Game);
			Core_Menu_Changed();
			return Genesis_Started ? 1 : -1;
			break;

		case 2:		// 32X rom
			if (Game) _32X_Started = Init_32X(Game);
			Core_Menu_Changed();
			return _32X_Started ? 1 : -1;
			break;

		case 3:		// Sega CD image
			SegaCD_Started = Init_SegaCD_Or_CD32X(PhysicalName);	// gens64: a disc for the 32X too (24.12)
			Core_Menu_Changed();
			return SegaCD_Started ? 1 : -1;
			break;

		case 4:		// Sega CD 32X image
			break;
	}

	return -1;
}


// gens64: a cartridge with a Sega CD image (24.12, docs/cd-modes.md): mode 1 - the cartridge is the
// game (Init_Genesis), the Sega CD at 400000. A 32X ROM: not yet. 1: started, 0: nothing done, -1: error.
char Mode1_Rom[1024], Mode1_Iso[1024];

int Mode1_X32 = -1;	/* the 32X asked for the pair open (Reload_Rom_CD) */
int CD_Addon = 0;	/* gens64 (25.12): the add-on of a ROM + CD: 0 Auto, 1 Sega CD (mode 1), 2 MegaSD */
static int Mode1_Addon = 0;	/* the add-on of the pair open (Reload_Rom_CD) */

/* gens64 (25.12): Auto, as Genesis Plus GX: a .cue with the MegaSD's commands ("REM LOOP", "REM NOLOOP") is a
   disc for the MegaSD, unless the ROM is made for the Sega CD (device "C" in its header, or "FLUX") */
static int megasd_auto(const char *image)
{
	int i;
	const char *dot = strrchr(image, '.');
	if (!dot || stricmp(dot, ".cue") || !CUE_Is_MegaSD(image))
		return 0;
	for (i = 0x190; i < 0x1A0; i++)
		if (Rom_Data[i ^ 1] == 'C')
			return 0;
	for (i = 0x120; i < 0x150 - 4; i++)
		if (Rom_Data[i ^ 1] == 'F' && Rom_Data[(i + 1) ^ 1] == 'L' && Rom_Data[(i + 2) ^ 1] == 'U' && Rom_Data[(i + 3) ^ 1] == 'X')
			return 0;
	return 1;
}

/* x32: -1 by the ROM (a 32X ROM: with the 32X), 0 without the 32X (a 32X ROM: its 68000 part), 1 with it
   (a 32X ROM only: a Mega Drive cartridge through the 32X is not done) */
int Open_Rom_CD(const char *rom, const char *iso, int x32)
{
	char Name[1024], isoname[1024];
	snprintf(Name, sizeof(Name), "%s", rom);
	snprintf(isoname, sizeof(isoname), "%s", iso);	// (the names may be Mode1_Rom / Mode1_Iso)
	Core_Chdir(Gens_Path);
	char LogicalName[1024], PhysicalName[1024];
	if (!Core_Obtain_File(Name, LogicalName, PhysicalName, "rom", s_nonRomExtensions, sizeof(s_nonRomExtensions)/sizeof(*s_nonRomExtensions)))
		return 0;
	int sys = Detect_Format(PhysicalName);
	if (sys < 1 || ((sys >> 1) != 1 && (sys >> 1) != 2))
	{
		Core_Release_Temp_Files("rom", NULL);
		return -1;	// a cartridge
	}
	int is32 = (sys >> 1) == 2;
	int want32 = x32 < 0 ? is32 : x32;
	if (want32 && !is32)
	{
		Core_Release_Temp_Files("rom", NULL);
		return -1;
	}
	Free_Rom(Game);
	Update_Recent_Rom(LogicalName);	// Recent_Rom[0]: the file now (Paprium, YX5200: files beside it)
	Update_Rom_Dir(LogicalName);
	snprintf(Rom_Logical_Name, sizeof(Rom_Logical_Name), "%s", LogicalName);
	Update_Rom_Name(LogicalName);
	Game = Load_Rom(NULL, PhysicalName, sys & 1);
	Core_Release_Temp_Files("rom", NULL);
	if (want32)
	{
		if (!Game || !(_32X_Started = Init_32X(Game)))	/* gens64 (24.12): Sega CD + 32X with the cartridge */
			return -1;
	}
	else if (!Game || !(Genesis_Started = Init_Genesis(Game)))
		return -1;
	// gens64 (25.12): the image may be in an archive ("archive|disc.cue"; one image of several chosen, the
	// files that are not images skipped): unpacked with its tracks, kept until the next game (category "rom")
	static const char *cd_ignore[] = { "gen", "smd", "md", "32x", "txt", "nfo", "htm", "html", "jpg", "jpeg", "png",
		"bmp", "gif", "mp3", "wav", "ogg", "flac", "lnk", "exe", "bat", "gmv", "gm2", "lua", "luasav", "sav", "srm",
		"brm", "cfg", "wch", "m3u", "gs*" };
	char isoLogical[1024], isoPhysical[1024];
	if (!Core_Obtain_File(isoname, isoLogical, isoPhysical, "rom", cd_ignore, sizeof(cd_ignore) / sizeof(*cd_ignore)))
	{
		Free_Rom(Game);
		return -1;
	}
	if (!want32 && (CD_Addon == 2 || (CD_Addon == 0 && megasd_auto(isoPhysical))))
	{
		// gens64 (25.12): the MegaSD's CD audio: the cartridge alone, the disc's tracks for its commands
		char title[512];
		if (!MegaSD_CD_Open(isoPhysical))
		{
			Core_Message("Warning", "The CD image could not be read.");
			Free_Rom(Game);
			return -1;
		}
		M68K_Reset(0, 1);	// the overlay in the read/write tables
		snprintf(title, sizeof(title), GENS_NAME " - %s + MegaSD", Rom_Name);
		Core_Set_Title(title);
	}
	else if (!Mode1_Attach_CD(isoPhysical))
	{
		Free_Rom(Game);
		return -1;
	}
	snprintf(Mode1_Rom, sizeof(Mode1_Rom), "%s", LogicalName);	// an archive: with the file chosen in it
	snprintf(Mode1_Iso, sizeof(Mode1_Iso), "%s", isoLogical);
	Mode1_X32 = want32;
	Mode1_Addon = CD_Addon;
	return 1;
}

int Reload_Rom_CD(void)
{
	CD_Addon = Mode1_Addon;
	return Open_Rom_CD(Mode1_Rom, Mode1_Iso, Mode1_X32);
}


// Rom is already in buffer, we just need to fill rom structure
// and do init stuff...
int Load_Rom_CC(char *Name, int Size)
{
	My_Rom = (Rom*) malloc(sizeof(Rom));

	if (!My_Rom)
	{
		Game = NULL;
		return NULL;
	}

	Update_Rom_Name(Name);
	Rom_Size = Size;
	Fill_Infos();

	Game = My_Rom;

	Genesis_Started = Init_Genesis(Game);
	return Genesis_Started;
}
 

Rom *Load_Bios(void *hWnd, char *Name)
{
	Core_Chdir(Gens_Path);

	char LogicalName[1024], PhysicalName[1024];
	if(!Core_Obtain_File(Name, LogicalName, PhysicalName, "bios", s_nonRomExtensions, sizeof(s_nonRomExtensions)/sizeof(*s_nonRomExtensions)))
		return 0;

	Free_Rom(Game);
	Core_Release_Temp_Files("bios", PhysicalName); // delete the old temporary file if any

	Game = Load_Rom(hWnd, PhysicalName, 0);
	Core_Release_Temp_Files("bios", NULL); // delete the temp file right away since it's fully in memory now

	return Game;
}

Rom *Load_Rom(void *hWnd, char *Name, int inter)
{
	Core_Chdir(Gens_Path);

	// gens64: only what the last ROM used (Rom_Data is 128 MB: clearing it all would make every page of
	// it resident)
	memset(Rom_Data, 0, Rom_Data_Used < sizeof(Rom_Data) ? Rom_Data_Used : sizeof(Rom_Data));
	Rom_Data_Used = 0;
	Rom_Size = 0;

	FILE* file = fopen(Name, "rb");
	if(file)
	{
		fseek(file, 0, SEEK_END);
		int len = ftell(file);
		fseek(file, 0, SEEK_SET);
		if(len <= sizeof(Rom_Data))
			Rom_Size = fread(Rom_Data, 1, len, file);
		Rom_Data_Used = Rom_Size;
		fclose(file);
	}

	My_Rom = (Rom*) malloc(sizeof(Rom));
	// freed later in Free_Rom

	if(!Rom_Size || !My_Rom)
		return NULL;

	if (inter) De_Interleave();

	Fill_Infos();

	return My_Rom;
}
 


unsigned short Calculate_Checksum(void)
{
	unsigned short checksum = 0;
	unsigned int i;

	if (!Game) return(0);
	
	for (i = 512; i < Rom_Size; i += 2)
	{
		checksum = (checksum + Rom_Data[i + 0]) & 0xFFFF;
		checksum = (checksum + (Rom_Data[i + 1] << 8)) & 0xFFFF;
	}

	return checksum;
}


void Fix_Checksum(void)
{
	unsigned short checks;
  
	if (!Game) return;

	checks = Calculate_Checksum();

	if (Rom_Size)
	{
		Rom_Data[0x18E] = checks & 0xFF;
		Rom_Data[0x18F] = checks >> 8;
		_32X_Rom[0x18E] = checks >> 8;;
		_32X_Rom[0x18F] = checks & 0xFF;
	}
}


unsigned int Calculate_CRC32(void)
{
	unsigned int crc = 0;

	Byte_Swap(Rom_Data, Rom_Size);
	crc = crc32(0, Rom_Data, Rom_Size);
	Byte_Swap(Rom_Data, Rom_Size);

	return crc;
}


int IPS_Patching(void)
{
	FILE *IPS_File;
	char Name[1024];
	unsigned char buf[16];
	unsigned int adr, len, i;

	Core_Chdir(Gens_Path);

	Rom_File_Name(Name, sizeof(Name), IPS_Dir, ".ips");

	IPS_File = fopen(Name, "rb");

	if (IPS_File == NULL) return 1;

	fseek(IPS_File, 0, SEEK_SET);

	fread(buf, 1, 5, IPS_File);
	buf[5] = 0;

	if (stricmp((char *) buf, "patch"))
	{
		fclose(IPS_File);
		return 2;
	}

	fread(buf, 1, 3, IPS_File);
	buf[3] = 0;

	while (stricmp((char *) buf, "eof"))
	{
		adr = (unsigned int) buf[2];
		adr += (unsigned int) (buf[1] << 8);
		adr += (unsigned int) (buf[0] << 16);

		if (fread(buf, 1, 2, IPS_File) == 0)
		{
			fclose(IPS_File);
			return 3;
		}

		len = (unsigned int) buf[1];
		len += (unsigned int) (buf[0] << 8);

		for(i = 0; i < len; i++)
		{
			if (fread(buf, 1, 1, IPS_File) == 0)
			{
				fclose(IPS_File);
				return 3;
			}

			if (adr < Rom_Size) Rom_Data[adr++] = buf[0];
		}

		if (fread(buf, 1, 3, IPS_File) == 0)
		{
			fclose(IPS_File);
			return 3;
		}

		buf[3] = 0;
	}

	fclose(IPS_File);
	
	return 0;
}


extern "C" int Gens64_Mem_Replaced;	/* save.cpp */
void Free_Rom(Rom *Rom_MD)
{
	Gens64_Mem_Replaced++;	/* gens64: another game (RAM Dump forgets its edits) */
	if (Game == NULL)
	{
		Save_Netplay = Save_Netplay_Next;	// gens64: the next game's SRAM / BRAM, netplay's or not
		return;
	}
	//CloseRamWindows();
	
	Core_Lua_Stop_All();

#ifdef CC_SUPPORT
	Core_CC_Close();
#endif

	if (SegaCD_Started) Save_BRAM();
	Save_SRAM();
	Save_Netplay = Save_Netplay_Next;
	Save_Patch_File();
	Core_Dumps_Stop();	// gens64: WAV and GYM dumps (interface)
	if (SegaCD_Started) Stop_CD();
	Core_Release_Temp_Files("disc", NULL); // gens64 (25.12): a disc put in by Open/Close CD Tray, from an archive
	YX5200_Close(); // gens64: closes the MP3 track
	Flash_CFI_Init(0); // gens64: flash save
	SVP_Close(); // gens64: SVP
	SF_Close(); // gens64: Super Fighter Team boards
	Paprium_Close(); // gens64: the Paprium music file
	Net_Play = 0;
	Genesis_Started = 0;
	_32X_Started = 0;
	SegaCD_Started = 0;
	SegaCD_Mode1 = 0;	// gens64
	MegaSD_CD_Close();	// gens64 (25.12)
	CD32X_Mode = 0;
	CD32X_RamCart = 0;
	Game = NULL;
	
	if (Rom_MD)
	{
		free(Rom_MD);
		Rom_MD = NULL;
	}

	if (Intro_Style == 3) Init_Genesis_Bios();
	
	Core_Set_Title(GENS_NAME " - Idle");
}

