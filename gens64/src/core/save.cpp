#include "core_host.h"	// gens64: no Windows API in the core (save.cpp: savestates, SRAM, BRAM)
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <io.h>
#include "save.h"
#include "cpu_68k.h"
#include "cpu_sh2.h"
#include "sh2.h"
#include "z80.h"
#include "cd_drive.h"	// gens64: was cd_aspi.h
#include "gens.h"
#include "gfx_cd.h"
#include "vdp_io.h"
#include "vdp_rend.h"
#include "vdp_32X.h"
#include "rom.h"
#include "mem_M68K.h"
#include "mem_S68K.h"
#include "mem_SH2.h"
#include "mem_Z80.h"
#include "ym2612.h"
#include "psg.h"
#include "pcm.h"
#include "pwm.h"
#include "lc89510.h"
#include "yx5200.h"
#include "paprium.h"
#include "eeprom_spi.h"
#include "flash_cfi.h"
#include "svp.h"
#include "megasd.h"
#include "megasd_cd.h"
#include "sfteam.h"
#include "cd_chd.h"
extern "C" int Gens64_Prefetch_Hack; extern "C" void Gens64_Prefetch_Flush(void);
#include "ggenie.h"
#include "io.h"
#include "misc.h"
#include "cd_sys.h"
#include "movie.h"
#include "luascript.h"
#include "core_state.h"	// gens64: instead of the interface headers
#include "sound_core.h"
#include "hackdefs.h"
#ifdef SONICMAPHACK
#include "SonicHackSuite.h"
#endif
#if defined(_DEBUG) && (LATEST_SAVESTATE_VERSION >= 9)
#include <assert.h>
#else
#define assert(x) (void)0
#endif

int Current_State = 0;
char State_Dir[1024] = "";
char SRAM_Dir[1024] = "";
char Netplay_Rom_Dir[1024] = "";	// gens64: ROMs offered to Kaillera; empty: the folder of the last ROM (Rom_Dir)
char BRAM_Dir[1024] = "";
extern char Lua_Dir [1024];
extern int Netplay_Own_M68K;	// G_main.cpp
unsigned short FrameBuffer[336 * 240];
unsigned int FrameBuffer32[336 * 240];
ALIGN16 unsigned char State_Buffer[MAX_STATE_FILE_LENGTH];
unsigned char Version;

bool UseMovieStates;
bool SkipNextRerecordIncrement = false;
static unsigned char InBaseGenesis = 1;
//extern long x, y, xg, yg; // G_Main.cpp
extern "C" unsigned int Current_OUT_Pos, Current_OUT_Size; // cdda_dec.c (not used: the old format)
extern "C" int fatal_mp3_error; // cdda_dec.c (not used: the old format)
extern "C" char played_tracks_linear [105]; // cd_sys.c
extern "C" char Track_Played; // cd_file.c
extern "C" int FILE_Play_CD_LBA(int async);
extern int FS_Minimised;
extern bool skipLagNow, frameadvSkipLag_Rewind_State_Buffer_Valid;
extern int frameSearchFrames;
extern bool s_nextInputCondensedSet;

bool g_disableStatestateWarnings = false;
bool g_onlyCallSavestateCallbacks = false;

#ifdef _WIN32
	#define MINIMIZE								\
{Core_Sound_Clear();}	// gens64: dialogs open over the borderless full screen

	#define WARNINGBOX(message, title) \
	do{	if(!g_disableStatestateWarnings) { MINIMIZE \
		Core_Message(title, message); } } while(0)
#else
	#define WARNINGBOX(message, title) \
		if(!g_disableStatestateWarnings) fprintf(stderr, "%s: %s\n", title, message)
#endif


int s_lastStateNumberGotten = -1;

void Get_State_File_Name(char *name)
{
	s_lastStateNumberGotten = Current_State;

	char Ext[64] = ".gsX";

	Core_Chdir(Gens_Path);

	itoa(Current_State, Ext+3, 10);
	strcpy(name, State_Dir);
	Core_Mkdir(name); // added to avoid a crash
	strcat(name, Rom_Name);
	if (UseMovieStates && MainMovie.Status)
	{
		strcat(name," - ");
		char* slash = strrchr(MainMovie.FileName, '/');
		slash = max(slash, strrchr(MainMovie.FileName, '\\'));
		slash = max(slash, strrchr(MainMovie.FileName, '|'));
		if(slash)
			slash++;
		else
			slash = MainMovie.FileName;
		strcat(name,slash);
		name[strlen(name)-4] = '\0'; // note: strlen(Ext) instead of 4 would be wrong
	}
	strcat(name, Ext);
	// gens64: the states of the old versions, with the name cut at the first dot (Rom_File_Name)
	if (Rom_Name_Old[0] && !(UseMovieStates && MainMovie.Status))
	{
		char dir[1024];
		strcpy(dir, State_Dir);
		Rom_File_Name(name, 1024, dir, Ext);
	}
}
FILE *Get_State_File()
{
	char Name[2048];

	Core_Chdir(Gens_Path);

	Get_State_File_Name(Name);

	return fopen(Name, "rb");
}


extern int Debugger_Stopped;	// debugwindow.cpp (gens64)

extern "C" void TMSS_Off(void);

int Load_State_From_Buffer(unsigned char *buf)
{
	if (Debugger_Stopped) // gens64: the CPU is stopped mid-instruction at a debugger breakpoint
	{
		Core_Info("Not while stopped at a breakpoint");
		return 0;
	}
	if (!Game)
		return 0;

	if ((MainMovie.Status == MOVIE_PLAYING) || (MainMovie.Status == MOVIE_FINISHED))
	{
		fseek(MainMovie.File,0,SEEK_END);
		MainMovie.LastFrame = ((ftell(MainMovie.File) - 64)/3);
	}

	extern bool frameadvSkipLag_Rewind_State_Buffer_Valid;
	frameadvSkipLag_Rewind_State_Buffer_Valid = false;

	assert((((int)buf)&15) == 0); // want this for alignment performance reasons
	unsigned char* bufStart = buf;

	TMSS_Off();	// gens64: a state is of the game (24.12)
	buf += Import_Genesis(buf); //upthmodif - fixed for new, additive, length determination
	if (Ram_68k_2MB) // gens64: the 2 MB RAM follows the Genesis block (Genesis only)
	{
		memcpy(Ram_Ext, buf, RAM_EXT_SIZE);
		buf += RAM_EXT_SIZE;
	}
	if (Rom_Mapper == ROM_MAPPER_PAPRIUM && (!SegaCD_Started || SegaCD_Mode1) && !_32X_Started) // gens64: Paprium
	{
		Paprium_Load(buf);
		buf += PAPRIUM_STATE_SIZE;
	}
	if (Rom_Mapper == ROM_MAPPER_T5740 && (!SegaCD_Started || SegaCD_Mode1) && !_32X_Started) // gens64: Pier Solar's EEPROM
	{
		EEPROM_SPI_Load(buf);
		buf += EEPROM_SPI_STATE_SIZE;
	}
	if (Flash_CFI_On && (!SegaCD_Started || SegaCD_Mode1) && !_32X_Started) // gens64: flash save
	{
		Flash_CFI_Load(buf);
		buf += Flash_CFI_State_Size();
	}
	if (SVP_On && (!SegaCD_Started || SegaCD_Mode1) && !_32X_Started) // gens64: Virtua Racing's DSP
	{
		SVP_Load(buf);
		buf += SVP_STATE_SIZE;
	}
	if (SF_Type && (!SegaCD_Started || SegaCD_Mode1) && !_32X_Started) // gens64: Super Fighter Team boards
	{
		SF_Load(buf);
		buf += SF_STATE_SIZE;
		M68K_Update_Fetch();
	}
	if (Rom_Mapper == ROM_MAPPER_MEGASD && (!SegaCD_Started || SegaCD_Mode1) && !_32X_Started) // gens64: MegaSD cartridge area
	{
		MegaSD_Load(buf);
		buf += MEGASD_STATE_SIZE;
	}
	if (MegaSD_CD_On && !SegaCD_Started && !_32X_Started) // gens64 (25.12): the MegaSD's CD audio
	{
		MegaSD_CD_Load(buf);
		buf += MEGASD_CD_STATE_SIZE;
	}
	if (SegaCD_Started)
	{
		buf += Import_SegaCD(buf); // Uncommented - function now exists
	}
	if (_32X_Started)
	{
		buf += Import_32X(buf);
	}
	if (CD32X_RamCart) // gens64 (25.12): the 32X RAM cartridge with the Sega CD
	{
		memcpy(CD32X_Cart68k, buf, 0x400000);
		for (int i = 0; i < 0x400000; i++)
			_32X_Rom[i] = CD32X_Cart68k[i ^ 1];
		buf += 0x400000;
	}

	return buf - bufStart;
}

static const char* standardInconsistencyMessage = "Warning: The state you are loading is inconsistent with the current movie.\nYou should either load a different savestate, or turn off movie read-only mode and load this savestate again.";

void TruncateMovieToFrameCount()
{
	MainMovie.LastFrame=FrameCount;
	if(!Core_File_Writable(MainMovie.PhysicalFileName))	// gens64: read-only (or missing), as GetFileAttributes
		return;
	fseek(MainMovie.File,0,SEEK_SET);
	char *tempbuf = new char[64 + (FrameCount * 3)];
	fread(tempbuf,1,64 + (FrameCount * 3),MainMovie.File);
	fclose(MainMovie.File);
	MainMovie.File = fopen(MainMovie.PhysicalFileName,"wb");
	fseek(MainMovie.File,0,SEEK_SET);
	fwrite(tempbuf,1,64 + (FrameCount * 3),MainMovie.File);
	WriteMovieHeader(&MainMovie);
	fclose(MainMovie.File);
	MainMovie.File = fopen(MainMovie.PhysicalFileName,"r+b");
	delete[] tempbuf;
}

bool g_refreshScreenAfterLoad = true;
extern bool FakeVDPScreen;
/* gens64: a state loaded by the user (a file, a network game) or another game replaced the memory:
   RAM Dump forgets its edits (the internal loads of rewind, frame search... keep them) */
extern "C" { int Gens64_Mem_Replaced; }

int Load_State(char *Name)
{
	Gens64_Mem_Replaced++;
	if (Debugger_Stopped) // gens64: the CPU is stopped mid-instruction at a debugger breakpoint
	{
		Core_Info("Not while stopped at a breakpoint");
		return 0;
	}
	int stateNumber = s_lastStateNumberGotten;
	s_lastStateNumberGotten = -1;

	if(!g_onlyCallSavestateCallbacks)
	{

	FILE *f;
	unsigned char *buf;
	int len;

	len = GENESIS_STATE_LENGTH;
	if (!Genesis_Started && !SegaCD_Started && !_32X_Started)
		return 0;
	if (SegaCD_Started) len += SEGACD_LENGTH_EX;
	if (_32X_Started) len += G32X_LENGTH_EX;	// gens64: both with the Sega CD + 32X (24.12)
	if (CD32X_RamCart) len += 0x400000;	// gens64: its RAM cartridge (25.12)

	frameadvSkipLag_Rewind_State_Buffer_Valid = false;
	s_nextInputCondensedSet = false;
	if(skipLagNow)
	{
		skipLagNow = false;
		Paused = 1;
	}

	frameSearchFrames = -1;

	if(MainMovie.ReadOnly==0 && MainMovie.File)
	{
		if(!SkipNextRerecordIncrement)
			MainMovie.NbRerecords++;
		else
			SkipNextRerecordIncrement = false;
		if(!MainMovie.ReadOnly)
		{
			if (MainMovie.TriplePlayerHack)
				FrameCount=max(max(max(Track1_FrameCount,Track2_FrameCount),Track3_FrameCount),FrameCount);
			else
				FrameCount=max(max(Track1_FrameCount,Track2_FrameCount),FrameCount);
		}

		if(FrameCount != MainMovie.LastFrame)
			TruncateMovieToFrameCount();
	}

	buf = State_Buffer;

	if ((f = fopen(Name, "rb")) == NULL) return 0;
	fseek(f,0x50,SEEK_SET);
	char version = fgetc(f);
	fseek(f,0,SEEK_SET);
	if (version == 0x6) len += 0x1239;
	if (version == 0x7) len -= 5;
	// gens64: a Genesis state with the 2 MB RAM is longer
	if (version >= 9 && !SegaCD_Started && !_32X_Started)
	{
		unsigned char st[4];
		fseek(f, GENESIS_SETTINGS_OFFSET, SEEK_SET);
		if (fread(st, 1, 4, f) == 4 && st[0] == 'S' && (st[3] & 1))
			len += RAM_EXT_SIZE;
		fseek(f, 0, SEEK_SET);
	}
	// gens64 (25.12): the parts of the cartridge also in mode 1 (Pier Solar's EEPROM with the Sega CD), as
	// Save_State_To_Buffer writes them (the file was read 16 bytes short: the end of the Sega CD block lost)
	if (version >= 9 && (!SegaCD_Started || SegaCD_Mode1) && !_32X_Started)
	{
		if (Rom_Mapper == ROM_MAPPER_PAPRIUM) // gens64: Paprium's chip
			len += PAPRIUM_STATE_SIZE;
		if (Rom_Mapper == ROM_MAPPER_T5740) // gens64: Pier Solar's EEPROM
			len += EEPROM_SPI_STATE_SIZE;
		if (Flash_CFI_On) // gens64: flash save
			len += Flash_CFI_State_Size();
		if (SVP_On) // gens64: Virtua Racing's DSP
			len += SVP_STATE_SIZE;
		if (SF_Type) // gens64: Super Fighter Team boards
			len += SF_STATE_SIZE;
		if (Rom_Mapper == ROM_MAPPER_MEGASD) // gens64: MegaSD cartridge area
			len += MEGASD_STATE_SIZE;
		if (MegaSD_CD_On && !SegaCD_Started) // gens64 (25.12): the MegaSD's CD audio
			len += MEGASD_CD_STATE_SIZE;
		fseek(f, 0, SEEK_SET);
	}
	// gens64 (27.12): a Paprium state of the old layout (4.4 MB, before the compact one) is longer than this
	// session's: it is the last block, read it whole
	if (Rom_Mapper == ROM_MAPPER_PAPRIUM && !SegaCD_Started && !_32X_Started)
	{
		long size;
		fseek(f, 0, SEEK_END);
		size = ftell(f);
		fseek(f, 0, SEEK_SET);
		if (size > len && size <= (long)MAX_STATE_FILE_LENGTH)
			len = (int)size;
	}

	memset(buf, 0, len);
	if (fread(buf, 1, len, f))
	{
		if ((len = Load_State_From_Buffer(buf)) == 0)
			return 0;
#ifdef SONICMAPHACK
		fread(&x,4,1,f);
		fread(&xg,4,1,f);
		fread(&y,4,1,f);
		fread(&yg,4,1,f);
#endif
		int switched = 0; //Modif N - switched is for displaying "switched to playback" message
		bool truncate = false;

		// Modif N. -- I don't know why MainMovie.LastFrame gets calculated like it does above,
		// but it makes the movie length invalid whenever I load a savestate while recording and in non-readonly mode,
		// causing the movie to run past the end of where it should if I then switch to playback.
		// so I try to correct it here
		if(!MainMovie.ReadOnly)
		{
			int maxtrack = TRACK1 | TRACK2;
			if (MainMovie.TriplePlayerHack) maxtrack |= TRACK3;
			if((track & maxtrack) == maxtrack) // only do this if all tracks are on
				if ((MainMovie.File) && FrameCount != MainMovie.LastFrame)
					truncate = true;
		}

		if ((MainMovie.File) && !(FrameCount < MainMovie.LastFrame))
		{
			if(MainMovie.ReadOnly == 1 && MainMovie.Status != MOVIE_FINISHED)
			{
				char inconsistencyMessage[1024];
				sprintf(inconsistencyMessage, "%s\n\nReason: State is after the end of the current movie. (State is on frame %d, Movie ends on frame %d)", standardInconsistencyMessage, FrameCount, MainMovie.LastFrame);
				WARNINGBOX(inconsistencyMessage, "Movie End Warning");
			}
			MainMovie.Status = MOVIE_FINISHED;
			switched = 2;
		}
		if((MainMovie.File) && (MainMovie.Status != MOVIE_PLAYING)
			&& (MainMovie.ReadOnly == 1) && (FrameCount < MainMovie.LastFrame)) //Modif Upth - Allow switching to playback even if movie finished, if it hasn't been closed //Modif N - allow switching to playback if loading a state while recording in read-only mode
		{
			if (MainMovie.Status == MOVIE_RECORDING)
				WriteMovieHeader(&MainMovie);
			MainMovie.Status=MOVIE_PLAYING;
			switched = 1;
		}
	    if((MainMovie.File) && (MainMovie.Status != MOVIE_RECORDING) 
			&& (MainMovie.ReadOnly == 0)) //upthmodif - allow resume record even if we accidentally played past the end; so long as AutoCloseMovie is unchecked.
		{
			if(AutoBackupEnabled)
			{
				strncpy(Str_Tmp,MainMovie.FileName,1024);
				for(int i = strlen(Str_Tmp); i >= 0; i--) if(Str_Tmp[i] == '|') Str_Tmp[i] = '_';
				strcat(MainMovie.FileName,".gmv");
				MainMovie.FileName[strlen(MainMovie.FileName)-7]='b'; // ".bak"
				MainMovie.FileName[strlen(MainMovie.FileName)-6]='a';
				MainMovie.FileName[strlen(MainMovie.FileName)-5]='k';
				BackupMovieFile(&MainMovie);
				strncpy(MainMovie.FileName,Str_Tmp,1024);
				strncpy(MainMovie.PhysicalFileName,MainMovie.FileName,1024);
			}
			MainMovie.Status=MOVIE_RECORDING;
			switched = 3;
		}

		if (truncate)
			TruncateMovieToFrameCount();
		if (!(switched)) 
			sprintf(Str_Tmp, "STATE %d LOADED", Current_State);
		else if(switched == 1)
			sprintf(Str_Tmp, "STATE %d LOADED : SWITCHED TO PLAYBACK", Current_State);
		else if(switched == 2)
			sprintf(Str_Tmp, "STATE %d LOADED : MOVIE FINISHED", Current_State);
		else if(switched == 3)
			sprintf(Str_Tmp, "STATE %d LOADED : RECORDING RESUMED", Current_State);

		Core_Info(Str_Tmp);
	}

	//Modif N - bulletproof re-recording (loading)
	if((MainMovie.Status == MOVIE_RECORDING) && MainMovie.File)
	{
		unsigned long int temp = MainMovie.LastFrame;
		if (MainMovie.TriplePlayerHack)
		{
			if (track & TRACK1) Track1_FrameCount = max(temp,Track1_FrameCount);
			if (track & TRACK2) Track2_FrameCount = max(temp,Track2_FrameCount);
			if (track & TRACK3) Track3_FrameCount = max(temp,Track3_FrameCount);
		}
		else
		{
			if (track & TRACK1) Track1_FrameCount = max(temp,Track1_FrameCount);
			if (track & TRACK2) Track2_FrameCount = max(temp,Track2_FrameCount);
		}

		int m = fgetc(f);
		if(m == 'M' && !feof(f) && !ferror(f))
		{
			int pos = ftell(MainMovie.File);
			fseek(MainMovie.File,64,SEEK_SET);

			char* bla = new char [FrameCount*3];
			if(FrameCount*3 == fread(bla, 1, FrameCount*3, f))
				fwrite(bla, 1, FrameCount*3, MainMovie.File);
			delete[] bla;

			fseek(MainMovie.File,pos,SEEK_SET);
		}
	}

	//Modif N - consistency checking (loading)
	if((MainMovie.Status == MOVIE_PLAYING) && MainMovie.File)
	{
		unsigned long int temp = MainMovie.LastFrame;
		Track1_FrameCount = Track2_FrameCount = temp;
		if (MainMovie.TriplePlayerHack)
			Track3_FrameCount = temp;

		int m = fgetc(f);
		if (m != 'M')
		{
			char inconsistencyMessage[1024];
			sprintf(inconsistencyMessage, "Warning: The state you are loading is inconsistent with the current movie.\nYou should load a different savestate\nReason: Savestate contains no input data.");
			WARNINGBOX(inconsistencyMessage, "Desync Warning");
		}
		else if(!feof(f) && !ferror(f))
		{
			int pos = ftell(MainMovie.File);
			fseek(MainMovie.File,64,SEEK_SET);

			char* bla = new char [FrameCount*3]; // savestate movie input data
			char* bla2 = new char [FrameCount*3]; // playing movie input data
			if((FrameCount*3 != fread(bla, 1, FrameCount*3, f)) 
			|| (FrameCount*3 != fread(bla2, 1, FrameCount*3, MainMovie.File)))
			{
				char inconsistencyMessage[1024];
				sprintf(inconsistencyMessage, "%s\n\nReason: Unable to compare %d frames.", standardInconsistencyMessage, FrameCount);
				WARNINGBOX(inconsistencyMessage, "Desync Warning");
			}
 			else if(memcmp(bla,bla2,FrameCount*3))
			{
				int firstMismatch = -3;
				for(int i=0; i<(int)FrameCount*3; i++)
				{
					if(bla[i] != bla2[i])
					{
						firstMismatch = i;
						break;
					}
				}

				char inconsistencyMessage[1024];
				sprintf(inconsistencyMessage, "%s\n\nReason: Different input starting on frame %d.", standardInconsistencyMessage, firstMismatch/3);
				WARNINGBOX(inconsistencyMessage, "Desync Warning");
			}
			delete[] bla;
			delete[] bla2;

			fseek(MainMovie.File,pos,SEEK_SET);
		}
	}
	fclose(f);
	}

	Core_Lua_Load_State(stateNumber, Name);	// gens64: <state>.luasav and the Lua load callbacks (interface)

	Core_Ram_Search_Update();

	extern bool g_anyScriptsHighSpeed;
	if(g_refreshScreenAfterLoad && !g_anyScriptsHighSpeed)
	{
		FakeVDPScreen = true;
		Core_Show_Screen();
	}

	return 1;
}

// gens64: bytes of the state that hold host addresses (the Z80 core's PC and base, Starscream's I/O fetch
// base and PC): they differ between processes and builds, though the emulation is the same. Netplay
// leaves them out of its comparisons (fltk_netplay.cpp). Offsets from the start of the last state saved.
int Gens64_State_Volatile[8][2];
int Gens64_State_Volatile_Count;
static unsigned char *volatile_base;
static void note_volatile(const unsigned char *p, int n)
{
	if (volatile_base && Gens64_State_Volatile_Count < 8)
	{
		Gens64_State_Volatile[Gens64_State_Volatile_Count][0] = (int) (p - volatile_base);
		Gens64_State_Volatile[Gens64_State_Volatile_Count][1] = n;
		Gens64_State_Volatile_Count++;
	}
}

int Save_State_To_Buffer (unsigned char *buf)
{
	volatile_base = buf;	// gens64
	Gens64_State_Volatile_Count = 0;
	int r = Save_State_To_Buffer_(buf);
	volatile_base = NULL;
	return r;
}

// gens64 (25.12): the length Save_State_To_Buffer writes now (the Lua savestate objects are checked with it)
int Gens64_State_Length(void)
{
	int len = GENESIS_STATE_LENGTH;
	if (SegaCD_Started) len += SEGACD_LENGTH_EX;
	if (_32X_Started) len += G32X_LENGTH_EX; // gens64: both with the Sega CD + 32X (24.12)
	if (CD32X_RamCart) len += 0x400000; // gens64: its RAM cartridge (25.12)
	if (Ram_68k_2MB) len += RAM_EXT_SIZE;
	if ((!SegaCD_Started || SegaCD_Mode1) && !_32X_Started)
	{
		if (Rom_Mapper == ROM_MAPPER_PAPRIUM) len += PAPRIUM_STATE_SIZE;
		if (Rom_Mapper == ROM_MAPPER_T5740) len += EEPROM_SPI_STATE_SIZE;
		if (Flash_CFI_On) len += Flash_CFI_State_Size();
		if (SVP_On) len += SVP_STATE_SIZE;
		if (SF_Type) len += SF_STATE_SIZE;
		if (Rom_Mapper == ROM_MAPPER_MEGASD) len += MEGASD_STATE_SIZE;
		if (MegaSD_CD_On && !SegaCD_Started) len += MEGASD_CD_STATE_SIZE; // gens64 (25.12)
	}
	return len;
}

int Save_State_To_Buffer_ (unsigned char *buf)
{
	if (Debugger_Stopped) // gens64: the CPU is stopped mid-instruction at a debugger breakpoint
	{
		Core_Info("Not while stopped at a breakpoint");
		return 0;
	}
	assert((((int)buf)&15) == 0); // want this for alignment performance reasons
	int len;

	len = Gens64_State_Length(); // gens64 (25.12): the parts counted in one place (Upthmodif: additive length)

	memset(buf, 0, len);

	if (Gens64_Prefetch_Hack) Gens64_Prefetch_Flush(); // gens64: Escape 2042
	Export_Genesis(buf);
	buf += GENESIS_STATE_LENGTH; //upthmodif - fixed for new, additive, length determination
	if (Ram_68k_2MB)
	{
		memcpy(buf, Ram_Ext, RAM_EXT_SIZE);
		buf += RAM_EXT_SIZE;
	}
	if (Rom_Mapper == ROM_MAPPER_PAPRIUM && (!SegaCD_Started || SegaCD_Mode1) && !_32X_Started)
	{
		Paprium_Save(buf);
		buf += PAPRIUM_STATE_SIZE;
	}
	if (Rom_Mapper == ROM_MAPPER_T5740 && (!SegaCD_Started || SegaCD_Mode1) && !_32X_Started)
	{
		EEPROM_SPI_Save(buf);
		buf += EEPROM_SPI_STATE_SIZE;
	}
	if (Flash_CFI_On && (!SegaCD_Started || SegaCD_Mode1) && !_32X_Started)
	{
		Flash_CFI_Save(buf);
		buf += Flash_CFI_State_Size();
	}
	if (SVP_On && (!SegaCD_Started || SegaCD_Mode1) && !_32X_Started)
	{
		SVP_Save(buf);
		buf += SVP_STATE_SIZE;
	}
	if (SF_Type && (!SegaCD_Started || SegaCD_Mode1) && !_32X_Started)
	{
		SF_Save(buf);
		buf += SF_STATE_SIZE;
	}
	if (Rom_Mapper == ROM_MAPPER_MEGASD && (!SegaCD_Started || SegaCD_Mode1) && !_32X_Started)
	{
		MegaSD_Save(buf);
		buf += MEGASD_STATE_SIZE;
	}
	if (MegaSD_CD_On && !SegaCD_Started && !_32X_Started) // gens64 (25.12): the MegaSD's CD audio
	{
		MegaSD_CD_Save(buf);
		buf += MEGASD_CD_STATE_SIZE;
	}
	if (SegaCD_Started)
	{
		Export_SegaCD(buf); //upthmodif - uncommented, function now exiss
		buf += SEGACD_LENGTH_EX; //upthmodif - fixed for new, additive, length determination
	}
	if (_32X_Started)
	{
		Export_32X(buf);
		buf += G32X_LENGTH_EX; //upthmodif - fixed for new, additive, length determination
	}
	if (CD32X_RamCart)
	{
		memcpy(buf, CD32X_Cart68k, 0x400000);
		buf += 0x400000;
	}

	return len;
}
int Save_State (char *Name)
{
	if (Debugger_Stopped) // gens64: the CPU is stopped mid-instruction at a debugger breakpoint
	{
		Core_Info("Not while stopped at a breakpoint");
		return 0;
	}
	int stateNumber = s_lastStateNumberGotten;
	s_lastStateNumberGotten = -1;

	Core_Lua_Save_State(stateNumber, Name);	// gens64: the Lua save callbacks and <state>.luasav (interface)

	if(g_onlyCallSavestateCallbacks)
		return 1;

	FILE *f;
	unsigned char *buf;
	int len;

	buf = State_Buffer;

	if ((f = fopen(Name, "wb")) == NULL) return 0;
	if  ((len = Save_State_To_Buffer(buf)) == 0) return 0;
	fwrite(State_Buffer, 1, len, f);
#ifdef SONICMAPHACK
	fwrite(&x,4,1,f);
	fwrite(&xg,4,1,f);
	fwrite(&y,4,1,f);
	fwrite(&yg,4,1,f);
#endif

	//Modif N - bulletproof re-recording (saving)
	if(MainMovie.File && (MainMovie.Status != MOVIE_FINISHED) )
	{
		fputc('M', f);
		int pos = ftell(MainMovie.File);
		fseek(MainMovie.File,64,SEEK_SET);

		char* bla = new char [FrameCount*3];
		if(FrameCount*3 == fread(bla, 1, FrameCount*3, MainMovie.File))
			fwrite(bla, 1, FrameCount*3, f);
		delete[] bla;

		fseek(MainMovie.File,pos,SEEK_SET);
	}
	else
	{
		fputc('\0', f);
	}

	fclose(f);

	sprintf(Str_Tmp, "STATE %d SAVED", Current_State);
	Core_Info(Str_Tmp);

	return 1;
}

//Modif N. - added ImportData and ExportData because the import/export code was getting a little hairy without these
// The main advantage to using these, besides less lines of code, is that
// you can replace ImportData with ExportData, without changing anything else in the arguments,
// to go from import code to export code.
// ImportDataAuto/ExportDataAuto are like ImportData/ExportData except they also auto-increment the offset by the size

#ifdef _DEBUG // slow debug version:

	void ImportDataDebug(void* into, const void* data, unsigned int & offset, unsigned int numBytes, bool autoIncrement)
	{
		unsigned char* dst = (unsigned char *) into;
		const unsigned char* src = ((const unsigned char*) data) + offset;

		// if the assert here fails, add alignment padding of less than 16 bytes to make the condition true,
		// otherwise the load operation will run slower than it should in release.
		// (search for "alignment for performance" for examples,
		//  and note that the underlying buffers should have ALIGN16 prefixed to them)
		assert((numBytes < 0x100 || (int(src)&15) == (int(dst)&15) || (InBaseGenesis && !autoIncrement) || Version < 9) && "error: source and data are not correctly aligned with each other");

		// loop through copying 1 byte at a time out of the savestate data...
		for(unsigned int i = offset; i < offset + numBytes; i++)
		{
			*dst++ = *src++;
		}

		// if this is ImportDataAuto, increment the offset
		if(autoIncrement)
			offset += numBytes;
	}
	void ExportDataDebug(const void* from, void* data, unsigned int & offset, unsigned int numBytes, bool autoIncrement)
	{
		const unsigned char* src = (const unsigned char *) from;
		unsigned char* dst = ((unsigned char*) data) + offset;

		// if the assert here fails, add alignment padding of less than 16 bytes to make the condition true,
		// otherwise the save operation will run slower than it should in release.
		// (search for "alignment for performance" for examples,
		//  and note that the underlying buffers should have ALIGN16 prefixed to them)
		assert((numBytes < 0x100 || (int(src)&15) == (int(dst)&15) || (InBaseGenesis && !autoIncrement) || Version < 9) && "error: source and data are not correctly aligned with each other");

		// loop through copying 1 byte at a time into the savestate data...
		for(unsigned int i = offset; i < offset + numBytes; i++)
		{
			assert((*dst == 0 || *dst == 0xFF) && "error: saved over the same byte twice");
			*dst++ = *src++;
		}

		// if this is ExportDataAuto, increment the offset
		if(autoIncrement)
			offset += numBytes;
	}
	void ImportData(void* into, const void* data, unsigned int offset, unsigned int numBytes) {
		ImportDataDebug(into, data, offset, numBytes, false);
	}
	void ExportData(const void* from, void* data, unsigned int offset, unsigned int numBytes) {
		ExportDataDebug(from, data, offset, numBytes, false);
	}
	void ImportDataAuto(void* into, const void* data, unsigned int & offset, unsigned int numBytes) {
		ImportDataDebug(into, data, offset, numBytes, true);
	}
	void ExportDataAuto(const void* from, void* data, unsigned int & offset, unsigned int numBytes) {
		ExportDataDebug(from, data, offset, numBytes, true);
	}

#else // fast version:

	#define ImportDataM(into, data, numBytes) memcpy(into, data,       numBytes)
	#define ExportDataM(from, data, numBytes) memcpy(      data, from, numBytes)

	template<unsigned int numBytes>
	void ImportDataT(void* dst, const void* src) {
 		ImportDataM(dst, src, numBytes);
	}
	template<unsigned int numBytes>
	void ExportDataT(const void* src, void* dst) {
		ExportDataM(src, dst, numBytes);
	}

	#ifndef _MSC_VER
		#define __forceinline __attribute__((always_inline))
	#endif

	// specializations to avoid the overhead of a memcpy call for really small copies:
	template<> __forceinline void ImportDataT<1>(void* dst, const void* src) { *(UINT8 *)dst = *(const UINT8 *)src; }
	template<> __forceinline void ExportDataT<1>(const void* src, void* dst) { *(UINT8 *)dst = *(const UINT8 *)src; }
	template<> __forceinline void ImportDataT<2>(void* dst, const void* src) { *(unsigned short*)dst = *(const unsigned short*)src; }
	template<> __forceinline void ExportDataT<2>(const void* src, void* dst) { *(unsigned short*)dst = *(const unsigned short*)src; }
	template<> __forceinline void ImportDataT<4>(void* dst, const void* src) { *(unsigned int*)dst = *(const unsigned int*)src; }
	template<> __forceinline void ExportDataT<4>(const void* src, void* dst) { *(unsigned int*)dst = *(const unsigned int*)src; }
	template<> __forceinline void ImportDataT<8>(void* dst, const void* src) { *(unsigned long long*)dst = *(const unsigned long long*)src; }
	template<> __forceinline void ExportDataT<8>(const void* src, void* dst) { *(unsigned long long*)dst = *(const unsigned long long*)src; }

	#define ImportData(into, data, offset, numBytes)          ImportDataT<numBytes>(into,((const UINT8*)(data))+(offset))
	#define ExportData(from, data, offset, numBytes)          ExportDataT<numBytes>(from,((      UINT8*)(data))+(offset))
	#define ImportDataAuto(into, data, offset, numBytes) do { ImportDataT<numBytes>(into,((const UINT8*)(data))+(offset)); offset += numBytes; } while(0)
	#define ExportDataAuto(from, data, offset, numBytes) do { ExportDataT<numBytes>(from,((      UINT8*)(data))+(offset)); offset += numBytes; } while(0)

#endif


/*

GST genecyst save file

Range        Size   Description
-----------  -----  -----------
00000-00002  3      "GST"
00006-00007  2      "\xE0\x40"
000FA-00112  24     VDP registers
00112-00191  128    Color RAM
00192-001E1  80     Vertical scroll RAM
001E4-003E3  512    YM2612 registers
00474-02473  8192   Z80 RAM
02478-12477  65536  68K RAM
12478-22477  65536  Video RAM

main 68000 registers
--------------------

00080-0009F : D0-D7
000A0-000BF : A0-A7
000C8 : PC
000D0 : SR
000D2 : USP
000D6 : SSP

Z80 registers
-------------

00404 : AF
00408 : BC
0040C : DE
00410 : HL
00414 : IX
00418 : IY
0041C : PC
00420 : SP
00424 : AF'
00428 : BC'
0042C : DE'
00430 : HL'

00434 : I
00435 : Unknow
00436 : IFF1 = IFF2
00437 : Unknow

The 'R' register is not supported.

Z80 State
---------

00438 : Z80 RESET
00439 : Z80 BUSREQ
0043A : Unknow
0043B : Unknow

0043C : Z80 BANK (DWORD)

Gens and Kega ADD
-----------------

00040 : last VDP Control data written (DWORD)
00044 : second write flag (1 for second write) 
00045 : DMA Fill flag (1 mean next data write will cause a DMA fill)
00048 : VDP write address (DWORD)

00050 : Version       (Genecyst=0 ; Kega=5 ; Gens=5)
00051 : Emulator ID   (Genecyst=0 ; Kega=0 ; Gens=1)
00052 : System ID     (Genesis=0 ; SegaCD=1 ; 32X=2 ; SegaCD32X=3)

00060-00070 : PSG registers (WORD).


SEGA CD
-------

+00000-00FFF : Gate array & sub 68K
+01000-80FFF : Prg RAM
+81000-C0FFF : Word RAM (2M mode arrangement)
+C1000-D0FFF : PCM RAM
+D1000-DFFFF : CDD & CDC data (16 kB cache include)

32X
---

main SH2
--------

+00000-00FFF : cache
+01000-011FF : IO registers
+01200-0123F : R0-R15
+01240 : SR
+01244 : GBR
+01248 : VBR
+0124C : MACL
+01250 : MACH
+01254 : PR
+01258 : PC
+0125C : State

sub SH2
-------

+01400-023FF : cache
+02400-025FF : IO registers
+02600-0263F : R0-R15
+02640 : SR
+02644 : GBR
+02648 : VBR
+0264C : MACL
+02650 : MACH
+02654 : PR
+02658 : PC
+0265C : State

others
------
// Fix 32X save state :
// enregistrer correctement les registres systèmes ...

+02700 : ADEN bit (bit 0)
+02701 : FM bit (bit 7)
+02702 : Master SH2 INT mask register
+02703 : Slave SH2 INT mask register
+02704 : 68000 32X rom bank register
+02705 : RV (Rom to VRAM DMA allowed) bit (bit 0)
+02710-0273F : FIFO stuff (not yet done)
+02740-0274F : 32X communication buffer
+02750-02759 : PWM registers
+02760-0276F : 32X VDP registers
+02800-029FF : 32X palette
+02A00-429FF : SDRAM
+42A00-829FF : FB1 & FB2

*/
/* gens64 (27.12): a state carries the pad types of ports 1 and 2 (3/6 buttons, Team Player, 4 Way Play).
   Gens RR took them always; gens-fltk takes them only while a movie records or plays, unless the
   option says always (Options > General > Movie). Gens.exe keeps the old way (1). */
int Gens64_State_Pads_Always = 1;
static unsigned int pad_type_ignored;
static int pad_types_from_state(void) { return Gens64_State_Pads_Always || Gens64_Movie_On(); }

int Import_Genesis(unsigned char * Data)
{
	unsigned char* src;
	int i;

//	VDP_Int = 0;
//	DMAT_Length = 0;
	int len = GENESIS_STATE_LENGTH;
	Version = Data[0x50];
	if (Version < 6) len -= 0x10000;

	InBaseGenesis = 1;

	for(i = 0; i < 0x80; i++) CRam[i] = Data[i + 0x112]; // note CRAM is an array of shorts...
	ImportData(VSRam, Data, 0x192, 0x50);
	ImportData(Ram_Z80, Data, 0x474, 0x2000);
	
	for(i = 0; i < 0x10000; i += 2)
	{
		Ram_68k[i + 0] = Data[i + 0x2478 + 1];
		Ram_68k[i + 1] = Data[i + 0x2478 + 0];
	}

	for(i = 0; i < 0x10000; i += 2)
	{
		VRam[i + 0] = Data[i + 0x12478 + 1];
		VRam[i + 1] = Data[i + 0x12478 + 0];
	}

	YM2612_Restore(Data + 0x1E4);

	if ((Version >= 2) && (Version < 4))
	{
		ImportData(&Ctrl, Data, 0x30, 7 * 4);

		Z80_State &= ~6;
		if (Data[0x440] & 1) Z80_State |= 2;
		if (Data[0x444] & 1) Z80_State |= 4;

		ImportData(&Bank_Z80, Data, 0x448, 4);

		ImportData(&PSG_Save, Data, 0x224B8, 8 * 4);
		PSG_Restore_State();
	}
	else if ((Version >= 4) || (Version == 0)) 		// New version compatible with Kega.
	{
		Z80_State &= ~6;

		if (Version == 4)
		{
			M_Z80.IM = Data[0x437];
			M_Z80.IFF.b.IFF1 = (Data[0x438] & 1) << 2;
			M_Z80.IFF.b.IFF2 = (Data[0x438] & 1) << 2;

			Z80_State |= (Data[0x439] & 1) << 1;
		}
		else
		{
			M_Z80.IM = 1;
			M_Z80.IFF.b.IFF1 = (Data[0x436] & 1) << 2;
			M_Z80.IFF.b.IFF2 = (Data[0x436] & 1) << 2;

			Z80_State |= ((Data[0x439] & 1) ^ 1) << 1;
			Z80_State |= ((Data[0x438] & 1) ^ 1) << 2;
		}

		src = (unsigned char *) &Ctrl;
		for(i = 0; i < 7 * 4; i++) *src++ = 0;

		Write_VDP_Ctrl(Data[0x40] + (Data[0x41] << 8));
		Write_VDP_Ctrl(Data[0x42] + (Data[0x43] << 8));

		Ctrl.Flag = Data[0x44];
		Ctrl.DMA = (Data[0x45] & 1) << 2;
		Ctrl.Access = Data[0x46] + (Data[0x47] << 8); //Nitsuja added this
		Ctrl.Address = Data[0x48] + (Data[0x49] << 8);
		
		ImportData(&Bank_Z80, Data, 0x43C, 4);

		if (Version >= 4)
		{
			for(i = 0; i < 8; i++)
				PSG_Save[i] = Data[i * 2 + 0x60] + (Data[i * 2 + 0x61] << 8);
			PSG_Restore_State();
		}
	}

	z80_Set_AF(&M_Z80, Data[0x404] + (Data[0x405] << 8));
	M_Z80.AF.b.FXY = Data[0x406]; //Modif N
	M_Z80.BC.w.BC = Data[0x408] + (Data[0x409] << 8);
	M_Z80.DE.w.DE = Data[0x40C] + (Data[0x40D] << 8);
	M_Z80.HL.w.HL = Data[0x410] + (Data[0x411] << 8);
	M_Z80.IX.w.IX = Data[0x414] + (Data[0x415] << 8);
	M_Z80.IY.w.IY = Data[0x418] + (Data[0x419] << 8);
	z80_Set_PC(&M_Z80, Data[0x41C] + (Data[0x41D] << 8));
	M_Z80.SP.w.SP = Data[0x420] + (Data[0x421] << 8);
	z80_Set_AF2(&M_Z80, Data[0x424] + (Data[0x425] << 8));
	M_Z80.BC2.w.BC2 = Data[0x428] + (Data[0x429] << 8);
	M_Z80.DE2.w.DE2 = Data[0x42C] + (Data[0x42D] << 8);
	M_Z80.HL2.w.HL2 = Data[0x430] + (Data[0x431] << 8);
	M_Z80.I = Data[0x434] & 0xFF;

	FrameCount=Data[0x22478]+(Data[0x22479]<<8)+(Data[0x2247A]<<16)+(Data[0x2247B]<<24);

//	MainMovie.NbRerecords++;
//	if(MainMovie.Status==MOVIE_RECORDING)
//		MainMovie.LastFrame=FrameCount;

	main68k_GetContext(&Context_68K);

	for(i = 0; i < 24; i++) Set_VDP_Reg(i, Data[0xFA + i]);
	
	ImportData(&Context_68K.dreg[0], Data, 0x80, 8 * 2 * 4);

	ImportData(&Context_68K.pc, Data, 0xC8, 4);

	ImportData(&Context_68K.sr, Data, 0xD0, 2);

	if ((Version >= 3) || (Version == 0))
	{
		if (Data[0xD1] & 0x20)
		{
			// Supervisor
			ImportData(&Context_68K.asp, Data, 0xD2, 2);
		}
		else
		{
			// User
			ImportData(&Context_68K.asp, Data, 0xD6, 2);
		}
	}

	unsigned int offset = 0x2247C; // used to be called GENESIS_LENGTH_EX1

	if(Version == 6)
	{
		//Modif N. - saving more stuff (although a couple of these are saved above in a weird way that I don't trust)

		ImportDataAuto(&Context_68K.dreg, Data, offset, 4*8);
		ImportDataAuto(&Context_68K.areg, Data, offset, 4*8);
		ImportDataAuto(&Context_68K.asp, Data, offset, 4);
		ImportDataAuto(&Context_68K.pc, Data, offset, 4);
		ImportDataAuto(&Context_68K.odometer, Data, offset, 4);
		ImportDataAuto(&Context_68K.interrupts, Data, offset, 8);
		ImportDataAuto(&Context_68K.sr, Data, offset, 2);
		ImportDataAuto(&Context_68K.contextfiller00, Data, offset, 2);

		ImportDataAuto(&VDP_Reg.H_Int, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Set1, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Set2, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Pat_ScrA_Adr, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Pat_ScrA_Adr, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Pat_Win_Adr, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Pat_ScrB_Adr, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Spr_Att_Adr, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Reg6, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.BG_Color, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Reg8, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Reg9, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.H_Int, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Set3, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Set4, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.H_Scr_Adr, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Reg14, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Auto_Inc, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Scr_Size, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Win_H_Pos, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Win_V_Pos, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Length_L, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Length_H, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Src_Adr_L, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Src_Adr_M, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Src_Adr_H, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Length, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Address, Data, offset, 4);

		ImportDataAuto(&Controller_1_Counter, Data, offset, 4);
		ImportDataAuto(&Controller_1_Delay, Data, offset, 4);
		ImportDataAuto(&Controller_1_State, Data, offset, 4);
		ImportDataAuto(&Controller_1_COM, Data, offset, 4);
		ImportDataAuto(&Controller_2_Counter, Data, offset, 4);
		ImportDataAuto(&Controller_2_Delay, Data, offset, 4);
		ImportDataAuto(&Controller_2_State, Data, offset, 4);
		ImportDataAuto(&Controller_2_COM, Data, offset, 4);
		ImportDataAuto(&Memory_Control_Status, Data, offset, 4);
		ImportDataAuto(&Cell_Conv_Tab, Data, offset, 4);
		ImportDataAuto(pad_types_from_state() ? &Controller_1_Type : &pad_type_ignored, Data, offset, 4);
		ImportDataAuto(&Controller_1_Up, Data, offset, 4);
		ImportDataAuto(&Controller_1_Down, Data, offset, 4);
		ImportDataAuto(&Controller_1_Left, Data, offset, 4);
		ImportDataAuto(&Controller_1_Right, Data, offset, 4);
		ImportDataAuto(&Controller_1_Start, Data, offset, 4);
		ImportDataAuto(&Controller_1_Mode, Data, offset, 4);
		ImportDataAuto(&Controller_1_A, Data, offset, 4);
		ImportDataAuto(&Controller_1_B, Data, offset, 4);
		ImportDataAuto(&Controller_1_C, Data, offset, 4);
		ImportDataAuto(&Controller_1_X, Data, offset, 4);
		ImportDataAuto(&Controller_1_Y, Data, offset, 4);
		ImportDataAuto(&Controller_1_Z, Data, offset, 4);
		ImportDataAuto(pad_types_from_state() ? &Controller_2_Type : &pad_type_ignored, Data, offset, 4);
		ImportDataAuto(&Controller_2_Up, Data, offset, 4);
		ImportDataAuto(&Controller_2_Down, Data, offset, 4);
		ImportDataAuto(&Controller_2_Left, Data, offset, 4);
		ImportDataAuto(&Controller_2_Right, Data, offset, 4);
		ImportDataAuto(&Controller_2_Start, Data, offset, 4);
		ImportDataAuto(&Controller_2_Mode, Data, offset, 4);
		ImportDataAuto(&Controller_2_A, Data, offset, 4);
		ImportDataAuto(&Controller_2_B, Data, offset, 4);
		ImportDataAuto(&Controller_2_C, Data, offset, 4);
		ImportDataAuto(&Controller_2_X, Data, offset, 4);
		ImportDataAuto(&Controller_2_Y, Data, offset, 4);
		ImportDataAuto(&Controller_2_Z, Data, offset, 4);

		ImportDataAuto(&DMAT_Length, Data, offset, 4);
		ImportDataAuto(&DMAT_Type, Data, offset, 4);
		ImportDataAuto(&DMAT_Tmp, Data, offset, 4);
		ImportDataAuto(&VDP_Current_Line, Data, offset, 4);
		ImportDataAuto(&VDP_Num_Vis_Lines, Data, offset, 4);
		ImportDataAuto(&VDP_Num_Vis_Lines, Data, offset, 4);
		ImportDataAuto(&Bank_M68K, Data, offset, 4);
		Bank_M68K &= 0x60000; // gens64 (25.12): an offset in the PRG RAM (a broken state: out of it)
		ImportDataAuto(&S68K_State, Data, offset, 4);
		ImportDataAuto(&Z80_State, Data, offset, 4);
		ImportDataAuto(&Last_BUS_REQ_Cnt, Data, offset, 4);
		ImportDataAuto(&Last_BUS_REQ_St, Data, offset, 4);
		ImportDataAuto(&Fake_Fetch, Data, offset, 4);
		ImportDataAuto(&Game_Mode, Data, offset, 4);
		ImportDataAuto(&CPU_Mode, Data, offset, 4);
		ImportDataAuto(&CPL_M68K, Data, offset, 4);
		ImportDataAuto(&CPL_S68K, Data, offset, 4);
		ImportDataAuto(&CPL_Z80, Data, offset, 4);
		ImportDataAuto(&Cycles_S68K, Data, offset, 4);
		ImportDataAuto(&Cycles_M68K, Data, offset, 4);
		ImportDataAuto(&Cycles_Z80, Data, offset, 4);
		ImportDataAuto(&VDP_Status, Data, offset, 4);
		ImportDataAuto(&VDP_Int, Data, offset, 4);
		ImportDataAuto(&Ctrl.Write, Data, offset, 4);
		ImportDataAuto(&Ctrl.DMA_Mode, Data, offset, 4);
		ImportDataAuto(&Ctrl.DMA, Data, offset, 4);
		//ImportDataAuto(&CRam_Flag, Data, offset, 4); //Causes screen to blank
		//offset+=4;
		ImportDataAuto(&LagCount, Data, offset, 4);
		ImportDataAuto(&VRam_Flag, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Length, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.Auto_Inc, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Length, Data, offset, 4);
	////	ImportDataAuto(VRam, Data, offset, 65536);
		ImportDataAuto(CRam, Data, offset, 512);
		ImportDataAuto(H_Counter_Table, Data, offset, 512 * 2);
	////	ImportDataAuto(Spr_Link, Data, offset, 4*256);
	////	extern int DMAT_Tmp, VSRam_Over;
	////	ImportDataAuto(&DMAT_Tmp, Data, offset, 4);
	////	ImportDataAuto(&VSRam_Over, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Length_L, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Length_H, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Src_Adr_L, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Src_Adr_M, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Src_Adr_H, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Length, Data, offset, 4);
		ImportDataAuto(&VDP_Reg.DMA_Address, Data, offset, 4);
	}
	else if (Version >= 7)
	{
		if(Version >= 9) offset += 4; // alignment for performance
		YM2612_Restore_Full(Data + offset); // some important parts of this weren't saved above
		offset += YM2612_FULL_STATE_SIZE;

		ImportDataAuto(&PSG, Data, offset, sizeof(struct _psg)); // some important parts of this weren't saved above
	
		//PC and BasePC are 32-bit pointers to system memory space. Only the low 16-bits of PC are valid in the emulated system
		//and BasePC is a pointer to the location (in system memory) of a particular variable
		//Since what BasePC's value _should_ be can change for a given state between sessions/instances
		//and will always be set correctly by the "z80_Set_PC" earlier, we should _not_ allow it to be overwritten here
		int Z80_BasePC = M_Z80.BasePC;
		int Z80_PC = M_Z80.PC.d;
		ImportDataAuto(&M_Z80, Data, offset, 0x5C); // some important parts of this weren't saved above
		M_Z80.PC.d = Z80_PC;
		M_Z80.BasePC = Z80_BasePC;
		ImportDataAuto(&M_Z80.RetIC, Data, offset, 4); // not sure about the last two variables, might as well save them too
		ImportDataAuto(&M_Z80.IntAckC, Data, offset, 4);

		ImportDataAuto(&Context_68K.dreg[0], Data, offset, 86); // some important parts of this weren't saved above

		if(Version >= 9) offset += 6; // alignment for performance
		ImportDataAuto(&Controller_1_State, Data, offset, 448); // apparently necessary (note: 448 == (((char*)&Controller_2D_Z)+sizeof(Controller_2D_Z) - (char*)&Controller_1_State))
	
		// apparently necessary
		ImportDataAuto(&VDP_Status, Data, offset, 4);
		ImportDataAuto(&VDP_Int, Data, offset, 4);
		ImportDataAuto(&VDP_Current_Line, Data, offset, 4);
		ImportDataAuto(&VDP_Num_Lines, Data, offset, 4);
		ImportDataAuto(&VDP_Num_Vis_Lines, Data, offset, 4);
		ImportDataAuto(&DMAT_Length, Data, offset, 4);
		ImportDataAuto(&DMAT_Type, Data, offset, 4);
		//ImportDataAuto(&CRam_Flag, Data, offset, 4); //emulator flag which causes Gens not to update its draw palette, but doesn't affect sync state
		ImportDataAuto(&LagCount, Data, offset, 4);
		ImportDataAuto(&VRam_Flag, Data, offset, 4);
		if(Version >= 9) offset += 12; // alignment for performance
		ImportDataAuto(&CRam, Data, offset, 256 * 2);

		// it's probably safer sync-wise to keep SRAM stuff in the savestate
		unsigned int preSRAMoffset = offset;
		offset += sizeof(SRAM);
		ImportDataAuto(&SRAM_Start, Data, offset, 4);
		ImportDataAuto(&SRAM_End, Data, offset, 4);
		ImportDataAuto(&SRAM_ON, Data, offset, 4);
		ImportDataAuto(&SRAM_Write, Data, offset, 4);
		ImportDataAuto(&SRAM_Custom, Data, offset, 4);
		unsigned int postSRAMoffset = offset;
		if(SRAM_End != SRAM_Start)
		{
			offset = preSRAMoffset;
			ImportDataAuto(&SRAM, Data, offset, sizeof(SRAM));
			offset = postSRAMoffset;
		}



		// this group I'm not sure about, they don't seem to be necessary but I'm keeping them around just in case
		ImportDataAuto(&Bank_M68K, Data, offset, 4);
		Bank_M68K &= 0x60000; // gens64 (25.12): an offset in the PRG RAM (a broken state: out of it)
		ImportDataAuto(&S68K_State, Data, offset, 4);
		ImportDataAuto(&Z80_State, Data, offset, 4);
		ImportDataAuto(&Last_BUS_REQ_Cnt, Data, offset, 4);
		ImportDataAuto(&Last_BUS_REQ_St, Data, offset, 4);
		ImportDataAuto(&Fake_Fetch, Data, offset, 4);
		ImportDataAuto(&Game_Mode, Data, offset, 4);
		ImportDataAuto(&CPU_Mode, Data, offset, 4);
		ImportDataAuto(&CPL_M68K, Data, offset, 4);
		ImportDataAuto(&CPL_S68K, Data, offset, 4);
		ImportDataAuto(&CPL_Z80, Data, offset, 4);
		ImportDataAuto(&Cycles_S68K, Data, offset, 4);
		ImportDataAuto(&Cycles_M68K, Data, offset, 4);
		ImportDataAuto(&Cycles_Z80, Data, offset, 4);
		ImportDataAuto(&Gen_Mode, Data, offset, 4);
		ImportDataAuto(&Gen_Version, Data, offset, 4);
		if(Version >= 9)
		{
			// gens64: 68000 speed and 2 MB RAM (see Export_Genesis); a state without them has the
			// standard values
			int sp = 100, ram = 0;
			if (Data[offset] == 'S')
			{
				sp = Data[offset + 1] | (Data[offset + 2] << 8);
				ram = Data[offset + 3] & 1;
			}
			if (Genesis_Started && !SegaCD_Started && !_32X_Started &&
				(sp != M68K_Speed_Setting || ram != Ram_2MB_Setting))
				Gens64_Set_M68K_Settings(sp, ram, false);
			offset += 12; // alignment for performance
		}
		ImportDataAuto(H_Counter_Table, Data, offset, 512 * 2);
		ImportDataAuto(&VDP_Reg, Data, offset, sizeof(VDP_Reg));
		ImportDataAuto(&Ctrl, Data, offset, sizeof(Ctrl));

		ImportDataAuto(&Context_68K.cycles_needed, Data, offset, 44);

		if (Version >= 8)
		{
			ImportDataAuto(&LagCountPersistent, Data, offset, 4);
			ImportDataAuto(&Lag_Frame, Data, offset, 1);
		}
		if(Version >= 9)
		{
			// gens64: the mapper of ROMs over 6 MB is kept in this alignment padding (see Export_Genesis)
			if ((Rom_Mapper || X32_Mapper) && Data[offset] == 'M')
			{
				memcpy(Mapper_Bank, Data + offset + 1, 8);
				Mapper_Ctrl = Data[offset + 9];
			}
			// gens64: the MP3 player's state takes the same padding ('Y')
			YX5200_Load(Data[offset] == 'Y' ? Data + offset : NULL);
			offset += 11; // alignment for performance
		}
	}

	Mapper_Restore(); // gens64: windows and code fetch regions from the bank registers (ROMs over 6 MB)
	main68k_SetContext(&Context_68K);

#ifdef _DEBUG
	if(Version == LATEST_SAVESTATE_VERSION)
	{
		int desiredoffset = GENESIS_STATE_LENGTH;
		assert(offset == desiredoffset);
		assert((offset&15) == 0); // also want this for alignment performance reasons
	}
#endif
	if(Version == 6)
		len += GENESIS_V6_LENGTH - GENESIS_STATE_LENGTH;
	else if(Version == 7)
		len += GENESIS_V7_LENGTH - GENESIS_STATE_LENGTH;
	else if(Version == 8)
		len += GENESIS_V8_LENGTH - GENESIS_STATE_LENGTH;
	//else if(Version == 9) // in the future...
	//	len += GENESIS_V9_LENGTH - GENESIS_STATE_LENGTH;
	return len;
}

void Export_Genesis(unsigned char * Data)
{
	S68000CONTEXT Context_68K; // Modif N.: apparently no longer necessary but I'm leaving it here just to be safe: purposely shadows the global Context_68K variable with this local copy to avoid tampering with it while saving
	unsigned char* src;
	int i;

	InBaseGenesis = 1;

	//if(DMAT_Length)
	  //WARNINGBOX("Saving during DMA transfer; savestate may be corrupt. Try advancing the frame and saving again.", "Warning");

	//   while (DMAT_Length) Update_DMA();      // Be sure to finish DMA before save //Modif N.: commented out because it may cause saving to change the current state

	Data[0x00] = 'G';
	Data[0x01] = 'S';
	Data[0x02] = 'T';
	Data[0x03] = 0x40;
	Data[0x04] = 0xE0;

	Version = LATEST_SAVESTATE_VERSION;
	Data[0x50] = Version;      // Version
	Data[0x51] = 0;      // Gens

	PSG_Save_State();

	for(i = 0; i < 8; i++)
	{
	  Data[0x60 + i * 2] = PSG_Save[i] & 0xFF;
	  Data[0x61 + i * 2] = (PSG_Save[i] >> 8) & 0xFF;
	}

	#ifdef _DEBUG
	int contextsize1 = main68k_GetContextSize();
	int contextsize2 = sizeof(Context_68K);
	assert(contextsize1 == contextsize2);
	#endif

	main68k_GetContext(&Context_68K);

	ExportData(&Context_68K.dreg[0], Data, 0x80, 8 * 2 * 4);

	ExportData(&Context_68K.pc, Data, 0xC8, 4);

	ExportData(&Context_68K.sr, Data, 0xD0, 2);

	if (Context_68K.sr & 0x2000)
	{
	  ExportData(&Context_68K.asp, Data, 0xD2, 4);
	  ExportData(&Context_68K.areg[7], Data, 0xD6, 4);
	}
	else
	{
	  ExportData(&Context_68K.asp, Data, 0xD6, 4);
	  ExportData(&Context_68K.areg[7], Data, 0xD2, 4);
	}

	ExportData(&Ctrl.Data, Data, 0x40, 4);

	Data[0x44] = Ctrl.Flag;
	Data[0x45] = (Ctrl.DMA >> 2) & 1;

	Data[0x46] = Ctrl.Access & 0xFF; //Nitsuja added this
	Data[0x47] = (Ctrl.Access >> 8) & 0xFF; //Nitsuja added this

	Data[0x48] = Ctrl.Address & 0xFF;
	Data[0x49] = (Ctrl.Address >> 8) & 0xFF;

	VDP_Reg.DMA_Length_L = VDP_Reg.DMA_Length & 0xFF;
	VDP_Reg.DMA_Length_H = (VDP_Reg.DMA_Length >> 8) & 0xFF;

	VDP_Reg.DMA_Src_Adr_L = VDP_Reg.DMA_Address & 0xFF;
	VDP_Reg.DMA_Src_Adr_M = (VDP_Reg.DMA_Address >> 8) & 0xFF;
	VDP_Reg.DMA_Src_Adr_H = (VDP_Reg.DMA_Address >> 16) & 0xFF;

	VDP_Reg.DMA_Src_Adr_H |= Ctrl.DMA_Mode & 0xC0;

	src = (unsigned char *) &(VDP_Reg.Set1);
	for(i = 0; i < 24; i++)
	{
	  Data[0xFA + i] = *src;
	  src += 4;
	}

	YM2612_Save(Data + 0x1E4);

	Data[0x404] = (unsigned char) (z80_Get_AF(&M_Z80) & 0xFF);
	Data[0x405] = (unsigned char) (z80_Get_AF(&M_Z80) >> 8);
	Data[0x406] = (unsigned char) (M_Z80.AF.b.FXY & 0xFF); //Modif N
	Data[0x407] = (unsigned char) 0; //Modif N
	Data[0x408] = (unsigned char) (M_Z80.BC.w.BC & 0xFF);
	Data[0x409] = (unsigned char) (M_Z80.BC.w.BC >> 8);
	Data[0x40C] = (unsigned char) (M_Z80.DE.w.DE & 0xFF);
	Data[0x40D] = (unsigned char) (M_Z80.DE.w.DE >> 8);
	Data[0x410] = (unsigned char) (M_Z80.HL.w.HL & 0xFF);
	Data[0x411] = (unsigned char) (M_Z80.HL.w.HL >> 8);
	Data[0x414] = (unsigned char) (M_Z80.IX.w.IX & 0xFF);
	Data[0x415] = (unsigned char) (M_Z80.IX.w.IX >> 8);
	Data[0x418] = (unsigned char) (M_Z80.IY.w.IY & 0xFF);
	Data[0x419] = (unsigned char) (M_Z80.IY.w.IY >> 8);
	Data[0x41C] = (unsigned char) (z80_Get_PC(&M_Z80) & 0xFF);
	Data[0x41D] = (unsigned char) ((z80_Get_PC(&M_Z80) >> 8) & 0xFF);
	Data[0x420] = (unsigned char) (M_Z80.SP.w.SP & 0xFF);
	Data[0x421] = (unsigned char) (M_Z80.SP.w.SP >> 8);
	Data[0x424] = (unsigned char) (z80_Get_AF2(&M_Z80) & 0xFF);
	Data[0x425] = (unsigned char) (z80_Get_AF2(&M_Z80) >> 8);
	Data[0x428] = (unsigned char) (M_Z80.BC2.w.BC2 & 0xFF);
	Data[0x429] = (unsigned char) (M_Z80.BC2.w.BC2 >> 8);
	Data[0x42C] = (unsigned char) (M_Z80.DE2.w.DE2 & 0xFF);
	Data[0x42D] = (unsigned char) (M_Z80.DE2.w.DE2 >> 8);
	Data[0x430] = (unsigned char) (M_Z80.HL2.w.HL2 & 0xFF);
	Data[0x431] = (unsigned char) (M_Z80.HL2.w.HL2 >> 8);
	Data[0x434] = (unsigned char) (M_Z80.I);
	Data[0x436] = (unsigned char) (M_Z80.IFF.b.IFF1 >> 2);

	Data[0x438] = (unsigned char) (((Z80_State & 4) >> 2) ^ 1);
	Data[0x439] = (unsigned char) (((Z80_State & 2) >> 1) ^ 1);

	ExportData(&Bank_Z80, Data, 0x43C, 4);

	for(i = 0; i < 0x80; i++) Data[i + 0x112] = (CRam[i] & 0xFF);
	ExportData(VSRam, Data, 0x192, 0x50);
	ExportData(Ram_Z80, Data, 0x474, 0x2000);

	for(i = 0; i < 0x10000; i += 2)
	{
	  Data[i + 0x2478 + 1] = Ram_68k[i + 0];
	  Data[i + 0x2478 + 0] = Ram_68k[i + 1];
	}

	for(i = 0; i < 0x10000; i += 2)
	{
	  Data[i + 0x12478 + 1] = VRam[i + 0];
	  Data[i + 0x12478 + 0] = VRam[i + 1];
	}
	Data[0x22478]=(unsigned char)(FrameCount&0xFF);   //Modif
	Data[0x22479]=(unsigned char)((FrameCount>>8)&0xFF);   //Modif
	Data[0x2247A]=(unsigned char)((FrameCount>>16)&0xFF);   //Modif
	Data[0x2247B]=(unsigned char)((FrameCount>>24)&0xFF);   //Modif

	// everything after this should use this offset variable for ease of extensibility
	// Modif U. - got rid of about 12 KB of 00 bytes.
	unsigned int offset = 0x2247C; // used to be called GENESIS_LENGTH_EX1

	// version 7 additions (version 6 additions deleted)
	{
		//Modif N. - saving more stuff (added everything after this)

		if(Version >= 9) offset += 4; // alignment for performance
		YM2612_Save_Full(Data + offset); // some important parts of this weren't saved above
		offset += YM2612_FULL_STATE_SIZE;

		ExportDataAuto(&PSG, Data, offset, sizeof(struct _psg));  // some important parts of this weren't saved above

		note_volatile(Data + offset + offsetof(Z80_CONTEXT, PC), 4);	// gens64: host addresses
		note_volatile(Data + offset + offsetof(Z80_CONTEXT, BasePC), 4);
		ExportDataAuto(&M_Z80, Data, offset, 0x5C); // some important parts of this weren't saved above
		ExportDataAuto(&M_Z80.RetIC, Data, offset, 4); // not sure about the last two variables, might as well save them too
		ExportDataAuto(&M_Z80.IntAckC, Data, offset, 4);

		ExportDataAuto(&Context_68K.dreg[0], Data, offset, 86); // some important parts of this weren't saved above

		if(Version >= 9) offset += 6; // alignment for performance
		ExportDataAuto(&Controller_1_State, Data, offset, 448);   // apparently necessary (note: 448 == (((char*)&Controller_2D_Z)+sizeof(Controller_2D_Z) - (char*)&Controller_1_State))

		// apparently necessary
		ExportDataAuto(&VDP_Status, Data, offset, 4);
		ExportDataAuto(&VDP_Int, Data, offset, 4);
		ExportDataAuto(&VDP_Current_Line, Data, offset, 4);
		ExportDataAuto(&VDP_Num_Lines, Data, offset, 4);
		ExportDataAuto(&VDP_Num_Vis_Lines, Data, offset, 4);
		ExportDataAuto(&DMAT_Length, Data, offset, 4);
		ExportDataAuto(&DMAT_Type, Data, offset, 4);
		//ExportDataAuto(&CRam_Flag, Data, offset, 4);
		ExportDataAuto(&LagCount, Data, offset, 4);
		ExportDataAuto(&VRam_Flag, Data, offset, 4);
		if(Version >= 9) offset += 12; // alignment for performance
		ExportDataAuto(&CRam, Data, offset, 256 * 2);

		// it's probably safer sync-wise to keep SRAM stuff in the savestate
		if(SRAM_End != SRAM_Start)
			ExportDataAuto(&SRAM, Data, offset, sizeof(SRAM));
		else
			offset += sizeof(SRAM);
		ExportDataAuto(&SRAM_Start, Data, offset, 4);
		ExportDataAuto(&SRAM_End, Data, offset, 4);
		ExportDataAuto(&SRAM_ON, Data, offset, 4);
		ExportDataAuto(&SRAM_Write, Data, offset, 4);
		ExportDataAuto(&SRAM_Custom, Data, offset, 4);

		// this group I'm not sure about, they don't seem to be necessary but I'm keeping them around just in case
		ExportDataAuto(&Bank_M68K, Data, offset, 4);
		ExportDataAuto(&S68K_State, Data, offset, 4);
		ExportDataAuto(&Z80_State, Data, offset, 4);
		ExportDataAuto(&Last_BUS_REQ_Cnt, Data, offset, 4);
		ExportDataAuto(&Last_BUS_REQ_St, Data, offset, 4);
		ExportDataAuto(&Fake_Fetch, Data, offset, 4);
		ExportDataAuto(&Game_Mode, Data, offset, 4);
		ExportDataAuto(&CPU_Mode, Data, offset, 4);
		ExportDataAuto(&CPL_M68K, Data, offset, 4);
		ExportDataAuto(&CPL_S68K, Data, offset, 4);
		ExportDataAuto(&CPL_Z80, Data, offset, 4);
		ExportDataAuto(&Cycles_S68K, Data, offset, 4);
		ExportDataAuto(&Cycles_M68K, Data, offset, 4);
		ExportDataAuto(&Cycles_Z80, Data, offset, 4);
		ExportDataAuto(&Gen_Mode, Data, offset, 4);
		ExportDataAuto(&Gen_Version, Data, offset, 4);
		if(Version >= 9)
		{
			// gens64: 68000 speed and 2 MB RAM in this alignment padding: 'S',
			// speed in % (16 bits), flags (bit 0: 2 MB RAM, whose 1984 KB follow the Genesis block).
			// Zero, as before, with the standard settings.
			assert(offset == GENESIS_SETTINGS_OFFSET);
			if (M68K_Speed != 100 || Ram_68k_2MB)
			{
				Data[offset] = 'S';
				Data[offset + 1] = (unsigned char)M68K_Speed;
				Data[offset + 2] = (unsigned char)(M68K_Speed >> 8);
				Data[offset + 3] = Ram_68k_2MB ? 1 : 0;
			}
			offset += 12; // alignment for performance
		}
		ExportDataAuto(H_Counter_Table, Data, offset, 512 * 2);
		ExportDataAuto(&VDP_Reg, Data, offset, sizeof(VDP_Reg));
		ExportDataAuto(&Ctrl, Data, offset, sizeof(Ctrl));

		note_volatile(Data + offset + offsetof(S68000CONTEXT, io_fetchbase) - offsetof(S68000CONTEXT, cycles_needed), 8);	// gens64
		ExportDataAuto(&Context_68K.cycles_needed, Data, offset, 44);

		// version 8 additions:
		{
			ExportDataAuto(&LagCountPersistent, Data, offset, 4);
			ExportDataAuto(&Lag_Frame, Data, offset, 1);
		}
		if(Version >= 9)
		{
			// gens64: ROMs over 6 MB: 'M', the 8 bank registers and the Everdrive control byte of the
			// mapper go into the 11 bytes of alignment padding; they stay 0 for all other ROMs, so
			// their savestates are byte for byte as before
			if (Rom_Mapper || X32_Mapper) // gens64: also 32X ROMs with the Sega mapper
			{
				Data[offset] = 'M';
				memcpy(Data + offset + 1, Mapper_Bank, 8);
				Data[offset + 9] = Mapper_Ctrl;
			}
			else if (YX5200_On) // gens64: MP3 player (4 MB ROMs, never with the mapper)
				YX5200_Save(Data + offset);
			offset += 11; // alignment for performance
		}
	}

#ifdef _DEBUG
	// assert that the final offset value equals our savestate size, otherwise we screwed up
	// if it fails, that probably means you have to add ((int)offset-(int)desiredoffset) to the last GENESIS_LENGTH_EX define
	int desiredoffset = GENESIS_STATE_LENGTH;
	assert(offset == desiredoffset);
	assert((offset&15) == 0); // also want this for alignment performance reasons
#endif
}

// gens64: the savestate stores CDC.Buffer as ((32 * 1024 * 2) + 2352) bytes, but Mem_S68k.asm only
// allocates (16 * 1024 * 2) + 2352 bytes for it. The rest of the block is whatever memory follows:
// the last variables of Mem_S68k.asm (LED_Status .. CD_Access_Timer, real emulation state), alignment
// padding, then the start of the next object, which in official builds is Mem_SH2.asm (_32X_Rom).
// Copy exactly those bytes explicitly, so the format and its side effects match official builds
// whatever the link order is.
#define CDC_BUFFER_BLOCK_SIZE ((32 * 1024 * 2) + 2352)
#define CDC_BUFFER_REAL_SIZE ((16 * 1024 * 2) + 2352)
#define CDC_BUFFER_TAIL_VARS_SIZE 0x2C // LED_Status .. CD_Access_Timer in Mem_S68k.asm
#define CDC_BUFFER_PAD_SIZE 0x0C      // up to the 64-byte aligned start of Mem_SH2.asm's .bss
static void CDCBufferBlock_Export(unsigned char *dst)
{
	memcpy(dst, CDC.Buffer, CDC_BUFFER_REAL_SIZE);
	dst += CDC_BUFFER_REAL_SIZE;
	memcpy(dst, &LED_Status, CDC_BUFFER_TAIL_VARS_SIZE);
	dst += CDC_BUFFER_TAIL_VARS_SIZE;
	memset(dst, 0, CDC_BUFFER_PAD_SIZE);
	dst += CDC_BUFFER_PAD_SIZE;
	memcpy(dst, _32X_Rom, CDC_BUFFER_BLOCK_SIZE - CDC_BUFFER_REAL_SIZE - CDC_BUFFER_TAIL_VARS_SIZE - CDC_BUFFER_PAD_SIZE);
}
static void CDCBufferBlock_Import(const unsigned char *src)
{
	memcpy(CDC.Buffer, src, CDC_BUFFER_REAL_SIZE);
	src += CDC_BUFFER_REAL_SIZE;
	memcpy(&LED_Status, src, CDC_BUFFER_TAIL_VARS_SIZE);
	src += CDC_BUFFER_TAIL_VARS_SIZE + CDC_BUFFER_PAD_SIZE;
	memcpy(_32X_Rom, src, CDC_BUFFER_BLOCK_SIZE - CDC_BUFFER_REAL_SIZE - CDC_BUFFER_TAIL_VARS_SIZE - CDC_BUFFER_PAD_SIZE);
}

int Import_SegaCD(unsigned char * Data) 
{
	S68000CONTEXT Context_sub68K;
	unsigned char *src;
	int i,j;

	InBaseGenesis = 0;

	sub68k_GetContext(&Context_sub68K);

	//sub68K bit goes here
		ImportData(&(Context_sub68K.dreg[0]), Data, 0x0, 8 * 4);
		ImportData(&(Context_sub68K.areg[0]), Data, 0x20, 8 * 4);
		ImportData(&(Context_sub68K.pc), Data, 0x48, 4);
		ImportData(&(Context_sub68K.sr), Data, 0x50, 2);
		
		if(Data[0x51] & 0x20)
		{
			// Supervisor
			ImportData(&Context_68K.asp, Data, 0x52, 4);
		}
		else
		{
			// User
			ImportData(&Context_68K.asp, Data, 0x56, 4);
		}

		
		ImportData(&Context_sub68K.odometer, Data, 0x5A, 4);

		ImportData(Context_sub68K.interrupts, Data, 0x60, 8);

		ImportData(&Ram_Word_State, Data, 0x6C, 4);
		Ram_Word_State &= 3; // gens64 (25.12): the values of a broken state, kept inside the arrays they index

	//here ends sub68k bit
	
	//sub68k_SetContext(&Context_sub68K); // Modif N. -- moved to later
	
	//PCM Chip Load
		ImportData(&PCM_Chip.Rate, Data, 0x100, 4);
		ImportData(&PCM_Chip.Enable, Data, 0x104, 4);
		ImportData(&PCM_Chip.Cur_Chan, Data, 0x108, 4);
		PCM_Chip.Cur_Chan &= 7;
		ImportData(&PCM_Chip.Bank, Data, 0x10C, 4);
		PCM_Chip.Bank &= 0xF000;

		for (j = 0; j < 8; j++)
		{
			ImportData(&PCM_Chip.Channel[j].ENV, Data, 0x120 + (j * 4 * 11), 4);
			ImportData(&PCM_Chip.Channel[j].PAN, Data, 0x124 + (j * 4 * 11), 4);
			ImportData(&PCM_Chip.Channel[j].MUL_L, Data, 0x128 + (j * 4 * 11), 4);
			ImportData(&PCM_Chip.Channel[j].MUL_R, Data, 0x12C + (j * 4 * 11), 4);
			ImportData(&PCM_Chip.Channel[j].St_Addr, Data, 0x130 + (j * 4 * 11), 4);
			ImportData(&PCM_Chip.Channel[j].Loop_Addr, Data, 0x134 + (j * 4 * 11), 4);
			ImportData(&PCM_Chip.Channel[j].Addr, Data, 0x138 + (j * 4 * 11), 4);
			ImportData(&PCM_Chip.Channel[j].Step, Data, 0x13C + (j * 4 * 11), 4);
			ImportData(&PCM_Chip.Channel[j].Step_B, Data, 0x140 + (j * 4 * 11), 4);
			ImportData(&PCM_Chip.Channel[j].Enable, Data, 0x144 + (j * 4 * 11), 4);
			ImportData(&PCM_Chip.Channel[j].Data, Data, 0x148 + (j * 4 * 11), 4);
			PCM_Chip.Channel[j].St_Addr &= 0x7FFFFFF; // gens64 (25.12): addresses of the PCM RAM (Update_PCM)
			PCM_Chip.Channel[j].Addr &= 0x7FFFFFF;
			PCM_Chip.Channel[j].Loop_Addr &= 0xFFFF;
		}
	//End PCM Chip Load

	//Init_RS_GFX(); //purge old GFX data
	//GFX State Load
		ImportData(&(Rot_Comp.Stamp_Size), Data, 0x300, 4);
		ImportData(&(Rot_Comp.Stamp_Map_Adr), Data, 0x304, 4);
		ImportData(&(Rot_Comp.IB_V_Cell_Size), Data, 0x308, 4);
		ImportData(&(Rot_Comp.IB_Adr), Data, 0x30C, 4);
		ImportData(&(Rot_Comp.IB_Offset), Data, 0x310, 4);
		ImportData(&(Rot_Comp.IB_H_Dot_Size), Data, 0x314, 4);
		ImportData(&(Rot_Comp.IB_V_Dot_Size), Data, 0x318, 4);
		ImportData(&(Rot_Comp.Vector_Adr), Data, 0x31C, 4);
		ImportData(&(Rot_Comp.Rotation_Running), Data, 0x320, 4);
	//End GFX State Load

	//gate array bit
		ImportData(&COMM.Flag, Data, 0x0500, 4);
		src = (unsigned char *) &COMM.Command;
		for (j = 0; j < 8 * 2; j+=2) for (i = 0; i < 2; i++) *src++ = Data[i + 0x0504 + j];
		src = (unsigned char *) &COMM.Status;
		for (j = 0; j < 8 * 2; j+=2) for (i = 0; i < 2; i++) *src++ = Data[i + 0x0514 + j];
		ImportData(&Memory_Control_Status, Data, 0x0524, 4);
		ImportData(&Init_Timer_INT3, Data, 0x0528, 4);
		ImportData(&Timer_INT3, Data, 0x052C, 4);
		ImportData(&Timer_Step, Data, 0x0530, 4);
		ImportData(&Int_Mask_S68K, Data, 0x0534, 4);
		ImportData(&Font_COLOR, Data, 0x0538, 4);
		ImportData(&Font_BITS, Data, 0x053C, 4);
		ImportData(&CD_Access_Timer, Data, 0x0540, 4);
		ImportData(&SCD.Status_CDC, Data, 0x0544, 4);
		ImportData(&SCD.Status_CDD, Data, 0x0548, 4);
		ImportData(&SCD.Cur_LBA, Data, 0x054C, 4);
		ImportData(&SCD.Cur_Track, Data, 0x0550, 4);
		if (SCD.Cur_Track > 100) SCD.Cur_Track = SCD.TOC.First_Track; // gens64 (25.12)
		ImportData(&S68K_Mem_WP, Data, 0x0554, 4);
		ImportData(&S68K_Mem_PM, Data, 0x0558, 4);
		// More goes here when found
	//here ends gate array bit

	//Misc Status Flags
		ImportData(&Ram_Word_State, Data, 0xF00, 4); //For determining 1M or 2M
		Ram_Word_State &= 3; // gens64 (25.12)
		ImportData(&LED_Status, Data, 0xF08, 4); //So the LED shows up properly
	//Word RAM state

	ImportData(Ram_Prg, Data, 0x1000, 0x80000); //Prg RAM
	
	//Word RAM
		if (Ram_Word_State >= 2) ImportData(Ram_Word_1M, Data, 0x81000, 0x40000); //1M mode
		else ImportData(Ram_Word_2M, Data, 0x81000, 0x40000); //2M mode
	//Word RAM end

	ImportData(Ram_PCM, Data, 0xC1000, 0x10000); //PCM RAM

	//CDD & CDC Data
		//CDD
			unsigned int CDD_Data[8]; //makes an array for reading CDD unsigned int Data into
			for (j = 0; j < 8; j++) {
				ImportData(&CDD_Data[j], Data, 0xD1000  + (4 * j), 4);
			}
			for(i = 0; i < 10; i++) CDD.Rcv_Status[i] = Data[0xD1020 + i];
			for(i = 0; i < 10; i++) CDD.Trans_Comm[i] = Data[0xD102A + i];
			CDD.Fader = CDD_Data[0];
			CDD.Control = CDD_Data[1];
			CDD.Cur_Comm = CDD_Data[2];
			CDD.Status = CDD_Data[3];
			CDD.Minute = CDD_Data[4];
			CDD.Seconde = CDD_Data[5];
			CDD.Frame = CDD_Data[6];
			CDD.Ext = CDD_Data[7];
			if (CDD.Status & PLAYING)
				if (IsAsyncAllowed()) // Modif N. -- disabled call to resume in synchronous mode (it's unnecessary there and can cause desyncs)
					FILE_Play_CD_LBA(0); // and replaced Resume_CDD_c7 with a call to preload the (new) current MP3 when a savestate is loaded (mainly for sound quality and camhack stability reasons), or do nothing if it's not an MP3
		//CDD end

		//CDC
			ImportData(&CDC.RS0, Data, 0xD1034, 4);
			ImportData(&CDC.RS1, Data, 0xD1038, 4);
			ImportData(&CDC.Host_Data, Data, 0xD103C, 4);
			ImportData(&CDC.DMA_Adr, Data, 0xD1040, 4);
			ImportData(&CDC.Stop_Watch, Data, 0xD1044, 4);
			ImportData(&CDC.COMIN, Data, 0xD1048, 4);
			ImportData(&CDC.IFSTAT, Data, 0xD104C, 4);
			ImportData(&CDC.DBC.N, Data, 0xD1050, 4);
			ImportData(&CDC.DAC.N, Data, 0xD1054, 4);
			ImportData(&CDC.HEAD.N, Data, 0xD1058, 4);
			ImportData(&CDC.PT.N, Data, 0xD105C, 4);
			ImportData(&CDC.WA.N, Data, 0xD1060, 4);
			ImportData(&CDC.STAT.N, Data, 0xD1064, 4);
			ImportData(&CDC.SBOUT, Data, 0xD1068, 4);
			ImportData(&CDC.IFCTRL, Data, 0xD106C, 4);
			ImportData(&CDC.CTRL.N, Data, 0xD1070, 4);
			// gens64 (25.12): the places in CDC.Buffer (32 KB x 2 + 2352) of a broken state inside it
			if ((unsigned) CDC.DAC.N > 0xFFFF) CDC.DAC.N &= 0xFFFF;
			if ((unsigned) CDC.PT.N > 0xFFFF) CDC.PT.N &= 0xFFFF;
			if ((unsigned) CDC.WA.N > 0xFFFF) CDC.WA.N &= 0xFFFF;

			unsigned int offset = 0xD1074; // used to be called SEGACD_LENGTH_EX1 - sizeof(CDC.Buffer)
			
			if(Version >= 9) offset += 4; // alignment for performance

			CDCBufferBlock_Import(Data + offset); offset += CDC_BUFFER_BLOCK_SIZE; //Modif N. - added the *2 because the buffer appears to be that large (gens64: see CDCBufferBlock_Import)
		//CDC end
	//CDD & CDC Data end

	if (Version >= 7)
	{
		//Modif N. - extra stuff added to save/set for synchronization reasons
		// I'm not sure how much of this really needs to be saved, should check it sometime
		if(Version <= 8)
			assert(offset == 0xE19A4 /*used to be called SEGACD_LENGTH_EX1*/);

		ImportDataAuto(&File_Add_Delay, Data, offset, 4);
//		ImportDataAuto(CD_Audio_Buffer_L, Data, offset, 4*8192); // removed, seems to be unnecessary
//		ImportDataAuto(CD_Audio_Buffer_R, Data, offset, 4*8192); // removed, seems to be unnecessary
		ImportDataAuto(&CD_Audio_Buffer_Read_Pos, Data, offset, 4);
		ImportDataAuto(&CD_Audio_Buffer_Write_Pos, Data, offset, 4);
		ImportDataAuto(&CD_Audio_Starting, Data, offset, 4);
		ImportDataAuto(&CD_Present, Data, offset, 4);
		{
			int loaded = CD_Load_System; // gens64: the image type is that of the loaded disc, not of the state (CHD)
			ImportDataAuto(&CD_Load_System, Data, offset, 4);
			if (CHD_On) CD_Load_System = loaded;
		}
		ImportDataAuto(&CD_Timer_Counter, Data, offset, 4);
		ImportDataAuto(&CDD_Complete, Data, offset, 4);
		ImportDataAuto(&track_number, Data, offset, 4);
		ImportDataAuto(&CD_timer_st, Data, offset, 4);
		ImportDataAuto(&CD_LBA_st, Data, offset, 4);
		ImportDataAuto(&CDC_Decode_Reg_Read, Data, offset, 4);

		if(Version >= 9) offset += 8; // alignment for performance
		ImportDataAuto(&SCD, Data, offset, sizeof(SCD));
		//ImportDataAuto(&CDC, Data, offset, sizeof(CDC)); // removed, seems unnecessary/redundant
		ImportDataAuto(&CDD, Data, offset, sizeof(CDD));
		ImportDataAuto(&COMM, Data, offset, sizeof(COMM));

		ImportDataAuto(Ram_Backup, Data, offset, sizeof(Ram_Backup));
		int preBramExOffset = offset;
		if(BRAM_Ex_State & 0x100)
		{
			switch(BRAM_Ex_Size)
			{
			case 0: ImportData(Ram_Backup_Ex, Data, offset, (8<<0)*1024); break;
			case 1: ImportData(Ram_Backup_Ex, Data, offset, (8<<1)*1024); break;
			case 2: ImportData(Ram_Backup_Ex, Data, offset, (8<<2)*1024); break;
   default: case 3: ImportData(Ram_Backup_Ex, Data, offset, (8<<3)*1024); break;
			}
		}
		offset = preBramExOffset + sizeof(Ram_Backup_Ex);

		ImportDataAuto(&Rot_Comp, Data, offset, sizeof(Rot_Comp));
		{
			// gens64: the graphics ASIC keeps host pointers (into Word RAM and to its drawing routine);
			// states hold them as the official r341 build has them, see gfx_cd_asm.c
			unsigned int gfxPtr[4];
			ImportDataAuto(&gfxPtr[0], Data, offset, 4);
			ImportDataAuto(&gfxPtr[1], Data, offset, 4);
			ImportDataAuto(&gfxPtr[2], Data, offset, 4);
			ImportDataAuto(&gfxPtr[3], Data, offset, 4);
			ImportDataAuto(&Float_Part, Data, offset, 4);
			ImportDataAuto(&Draw_Speed, Data, offset, 4);
			ImportDataAuto(&XS, Data, offset, 4);
			ImportDataAuto(&YS, Data, offset, 4);
			ImportDataAuto(&DXS, Data, offset, 4);
			ImportDataAuto(&DYS, Data, offset, 4);
			ImportDataAuto(&XD, Data, offset, 4);
			ImportDataAuto(&YD, Data, offset, 4);
			ImportDataAuto(&XD_Mul, Data, offset, 4);
			ImportDataAuto(&H_Dot, Data, offset, 4);
			Gens64_GFX_State_Import(gfxPtr);
		}

		ImportDataAuto(&Context_sub68K.cycles_needed, Data, offset, 44);
		ImportDataAuto(&Rom_Data[0x72], Data, offset, 2); 	//Sega CD games can overwrite the low two bytes of the Horizontal Interrupt vector

		ImportDataAuto(&fatal_mp3_error, Data, offset, 4);
		ImportDataAuto(&Current_OUT_Pos, Data, offset, 4);
		ImportDataAuto(&Current_OUT_Size, Data, offset, 4);
		ImportDataAuto(&Track_Played, Data, offset, 1);
		ImportDataAuto(played_tracks_linear, Data, offset, 100);
		//ImportDataAuto(&Current_IN_Pos, Data, offset, 4)? // don't save this; bad things happen

		if(Version >= 9) offset += 5; // alignment for performance

#ifdef _DEBUG
		if(Version == LATEST_SAVESTATE_VERSION)
		{
			int desiredoffset = SEGACD_LENGTH_EX;
			assert(offset == desiredoffset);
			assert((offset&15) == 0); // also want this for alignment performance reasons
		}
#endif
	}

	sub68k_SetContext(&Context_sub68K); // Modif N. -- moved here from earlier in the function

	M68K_Set_Prg_Ram();
	MS68K_Set_Word_Ram();

	int len = SEGACD_LENGTH_EX;
	if(Version <= 8)
		len += SEGACD_V8_LENGTH_EX - SEGACD_LENGTH_EX;
	//else if(Version == 9) // in the future...
	//	len += SEGACD_V9_LENGTH_EX - SEGACD_LENGTH_EX;
	return len;
}

void Export_SegaCD(unsigned char * Data) 
{
	S68000CONTEXT Context_sub68K;
	unsigned char *src;
	int i,j;

	InBaseGenesis = 0;

	sub68k_GetContext(&Context_sub68K);

	//sub68K bit goes here
		ExportData(&Context_sub68K.dreg[0], Data, 0x0, 8 * 4);
		ExportData(&Context_sub68K.areg[0], Data, 0x20, 8 * 4);
		ExportData(&Context_sub68K.pc, Data, 0x48, 4);
		ExportData(&Context_sub68K.sr, Data, 0x50, 2);

		if(Context_sub68K.sr & 0x2000)
		{
			ExportData(&Context_sub68K.asp, Data, 0x52, 4);
			ExportData(&Context_sub68K.areg[7], Data, 0x56, 4);
		}
		else
		{
			ExportData(&Context_sub68K.asp, Data, 0x56, 4);
			ExportData(&Context_sub68K.areg[7], Data, 0x52, 4);
		}
		ExportData(&Context_sub68K.odometer, Data, 0x5A, 4);

		ExportData(Context_sub68K.interrupts, Data, 0x60, 8);

		ExportData(&Ram_Word_State, Data, 0x6C, 4);

	//here ends sub68k bit

	//PCM Chip dump
		ExportData(&PCM_Chip.Rate, Data, 0x100, 4);
		ExportData(&PCM_Chip.Enable, Data, 0x104, 4);
		ExportData(&PCM_Chip.Cur_Chan, Data, 0x108, 4);
		ExportData(&PCM_Chip.Bank, Data, 0x10C, 4);

		for (j = 0; j < 8; j++)
		{
			ExportData(&PCM_Chip.Channel[j].ENV, Data, 0x120 + (j * 4 * 11), 4);
			ExportData(&PCM_Chip.Channel[j].PAN, Data, 0x124 + (j * 4 * 11), 4);
			ExportData(&PCM_Chip.Channel[j].MUL_L, Data, 0x128 + (j * 4 * 11), 4);
			ExportData(&PCM_Chip.Channel[j].MUL_R, Data, 0x12C + (j * 4 * 11), 4);
			ExportData(&PCM_Chip.Channel[j].St_Addr, Data, 0x130 + (j * 4 * 11), 4);
			ExportData(&PCM_Chip.Channel[j].Loop_Addr, Data, 0x134 + (j * 4 * 11), 4);
			ExportData(&PCM_Chip.Channel[j].Addr, Data, 0x138 + (j * 4 * 11), 4);
			ExportData(&PCM_Chip.Channel[j].Step, Data, 0x13C + (j * 4 * 11), 4);
			ExportData(&PCM_Chip.Channel[j].Step_B, Data, 0x140 + (j * 4 * 11), 4);
			ExportData(&PCM_Chip.Channel[j].Enable, Data, 0x144 + (j * 4 * 11), 4);
			ExportData(&PCM_Chip.Channel[j].Data, Data, 0x148 + (j * 4 * 11), 4);
		}
	//End PCM Chip Dump

	//GFX State Dump
		ExportData(&Rot_Comp.Stamp_Size, Data, 0x300, 4);
		ExportData(&Rot_Comp.Stamp_Map_Adr, Data, 0x304, 4);
		ExportData(&Rot_Comp.IB_V_Cell_Size, Data, 0x308, 4);
		ExportData(&Rot_Comp.IB_Adr, Data, 0x30C, 4);
		ExportData(&Rot_Comp.IB_Offset, Data, 0x310, 4);
		ExportData(&Rot_Comp.IB_H_Dot_Size, Data, 0x314, 4);
		ExportData(&Rot_Comp.IB_V_Dot_Size, Data, 0x318, 4);
		ExportData(&Rot_Comp.Vector_Adr, Data, 0x31C, 4);
		ExportData(&Rot_Comp.Rotation_Running, Data, 0x320, 4);
	//End GFX State Dump

	//gate array bit
		ExportData(&COMM.Flag, Data, 0x0500, 4);
		src = (unsigned char *) &COMM.Command;
		for (j = 0; j < 8 * 2; j+=2) for (i = 0; i < 2; i++) Data[i + 0x0504 + j] = *src++;
		src = (unsigned char *) &COMM.Status;
		for (j = 0; j < 8 * 2; j+=2) for (i = 0; i < 2; i++) Data[i + 0x0514 + j] = *src++;
		ExportData(&Memory_Control_Status, Data, 0x0524, 4);
		ExportData(&Init_Timer_INT3, Data, 0x0528, 4);
		ExportData(&Timer_INT3, Data, 0x052C, 4);
		ExportData(&Timer_Step, Data, 0x0530, 4);
		ExportData(&Int_Mask_S68K, Data, 0x0534, 4);
		ExportData(&Font_COLOR, Data, 0x0538, 4);
		ExportData(&Font_BITS, Data, 0x053C, 4);
		ExportData(&CD_Access_Timer, Data, 0x0540, 4);
		ExportData(&SCD.Status_CDC, Data, 0x0544, 4);
		ExportData(&SCD.Status_CDD, Data, 0x0548, 4);
		ExportData(&SCD.Cur_LBA, Data, 0x054C, 4);
		ExportData(&SCD.Cur_Track, Data, 0x0550, 4);
		ExportData(&S68K_Mem_WP, Data, 0x0554, 4);
		ExportData(&S68K_Mem_PM, Data, 0x0558, 4);
		// More goes here When found
	//here ends gate array bit

	//Misc Status Flags
		ExportData(&Ram_Word_State, Data, 0xF00, 4); //For determining 1M or 2M
		ExportData(&LED_Status, Data, 0xF08, 4); //So the LED shows up properly
	//Word RAM state

	ExportData(Ram_Prg, Data, 0x1000, 0x80000); //Prg RAM
	
	//Word RAM
		if (Ram_Word_State >= 2) ExportData(Ram_Word_1M, Data, 0x81000, 0x40000); //1M mode
		else ExportData(Ram_Word_2M, Data, 0x81000, 0x40000); //2M mode
	//Word RAM end

	ExportData(Ram_PCM, Data, 0xC1000, 0x10000); //PCM RAM

	//CDD & CDC Data
		//CDD
			unsigned int CDD_src[8] = {CDD.Fader,CDD.Control,CDD.Cur_Comm,CDD.Status,CDD.Minute,CDD.Seconde,CDD.Frame,CDD.Ext}; // Makes an array for easier loop construction
			for (j = 0; j < 8; j++) {
				ExportData(&CDD_src[j], Data, 0xD1000  + (4 * j), 4);
			}
			for(i = 0; i < 10; i++) Data[0xD1020 + i] = CDD.Rcv_Status[i];
			for(i = 0; i < 10; i++) Data[0xD102A + i] = CDD.Trans_Comm[i];
		//CDD end

		//CDC
			ExportData(&CDC.RS0, Data, 0xD1034, 4);
			ExportData(&CDC.RS1, Data, 0xD1038, 4);
			ExportData(&CDC.Host_Data, Data, 0xD103C, 4);
			ExportData(&CDC.DMA_Adr, Data, 0xD1040, 4);
			ExportData(&CDC.Stop_Watch, Data, 0xD1044, 4);
			ExportData(&CDC.COMIN, Data, 0xD1048, 4);
			ExportData(&CDC.IFSTAT, Data, 0xD104C, 4);
			ExportData(&CDC.DBC.N, Data, 0xD1050, 4);
			ExportData(&CDC.DAC.N, Data, 0xD1054, 4);
			ExportData(&CDC.HEAD.N, Data, 0xD1058, 4);
			ExportData(&CDC.PT.N, Data, 0xD105C, 4);
			ExportData(&CDC.WA.N, Data, 0xD1060, 4);
			ExportData(&CDC.STAT.N, Data, 0xD1064, 4);
			ExportData(&CDC.SBOUT, Data, 0xD1068, 4);
			ExportData(&CDC.IFCTRL, Data, 0xD106C, 4);
			ExportData(&CDC.CTRL.N, Data, 0xD1070, 4);

			unsigned int offset = 0xD1074; // used to be called SEGACD_LENGTH_EX1 - sizeof(CDC.Buffer)
			
			if(Version >= 9) offset += 4; // alignment for performance

			CDCBufferBlock_Export(Data + offset); offset += CDC_BUFFER_BLOCK_SIZE; //Modif N. - added the *2 because the buffer appears to be that large (gens64: see CDCBufferBlock_Export)
		//CDC end
	//CDD & CDC Data end

	//if (Version >= 7)
	//{
		//Modif N. - extra stuff added to save/set for synchronization reasons
		// I'm not sure how much of this really needs to be saved, should check it sometime

		ExportDataAuto(&File_Add_Delay, Data, offset, 4);
	//	ExportDataAuto(CD_Audio_Buffer_L, Data, offset, 4*8192); // removed, seems to be unnecessary
	//	ExportDataAuto(CD_Audio_Buffer_R, Data, offset, 4*8192); // removed, seems to be unnecessary
		ExportDataAuto(&CD_Audio_Buffer_Read_Pos, Data, offset, 4);
		ExportDataAuto(&CD_Audio_Buffer_Write_Pos, Data, offset, 4);
		ExportDataAuto(&CD_Audio_Starting, Data, offset, 4);
		ExportDataAuto(&CD_Present, Data, offset, 4);
		ExportDataAuto(&CD_Load_System, Data, offset, 4);
		ExportDataAuto(&CD_Timer_Counter, Data, offset, 4);
		ExportDataAuto(&CDD_Complete, Data, offset, 4);
		ExportDataAuto(&track_number, Data, offset, 4);
		ExportDataAuto(&CD_timer_st, Data, offset, 4);
		ExportDataAuto(&CD_LBA_st, Data, offset, 4);
		ExportDataAuto(&CDC_Decode_Reg_Read, Data, offset, 4);

		if(Version >= 9) offset += 8; // alignment for performance
		ExportDataAuto(&SCD, Data, offset, sizeof(SCD));
		//ExportDataAuto(&CDC, Data, offset, sizeof(CDC)); // removed, seems unnecessary/redundant
		ExportDataAuto(&CDD, Data, offset, sizeof(CDD));
		ExportDataAuto(&COMM, Data, offset, sizeof(COMM));

		ExportDataAuto(Ram_Backup, Data, offset, sizeof(Ram_Backup));
		int preBramExOffset = offset;
		if(BRAM_Ex_State & 0x100)
		{
			switch(BRAM_Ex_Size)
			{
				case 0: ExportData(Ram_Backup_Ex, Data, offset, (8<<0)*1024); break;
				case 1: ExportData(Ram_Backup_Ex, Data, offset, (8<<1)*1024); break;
				case 2: ExportData(Ram_Backup_Ex, Data, offset, (8<<2)*1024); break;
	   default: case 3: ExportData(Ram_Backup_Ex, Data, offset, (8<<3)*1024); break;
			}
		}
		offset = preBramExOffset + sizeof(Ram_Backup_Ex);


		ExportDataAuto(&Rot_Comp, Data, offset, sizeof(Rot_Comp));
		{
			unsigned int gfxPtr[4];	// gens64: official-build values, see gfx_cd_asm.c
			Gens64_GFX_State_Export(gfxPtr);
			ExportDataAuto(&gfxPtr[0], Data, offset, 4);
			ExportDataAuto(&gfxPtr[1], Data, offset, 4);
			ExportDataAuto(&gfxPtr[2], Data, offset, 4);
			ExportDataAuto(&gfxPtr[3], Data, offset, 4);
		}
		ExportDataAuto(&Float_Part, Data, offset, 4);
		ExportDataAuto(&Draw_Speed, Data, offset, 4);
		ExportDataAuto(&XS, Data, offset, 4);
		ExportDataAuto(&YS, Data, offset, 4);
		ExportDataAuto(&DXS, Data, offset, 4);
		ExportDataAuto(&DYS, Data, offset, 4);
		ExportDataAuto(&XD, Data, offset, 4);
		ExportDataAuto(&YD, Data, offset, 4);
		ExportDataAuto(&XD_Mul, Data, offset, 4);
		ExportDataAuto(&H_Dot, Data, offset, 4);

		note_volatile(Data + offset + offsetof(S68000CONTEXT, io_fetchbase) - offsetof(S68000CONTEXT, cycles_needed), 8);	// gens64
		ExportDataAuto(&Context_sub68K.cycles_needed, Data, offset, 44);
		ExportDataAuto(&Rom_Data[0x72], Data, offset, 2);	//Sega CD games can overwrite the low two bytes of the Horizontal Interrupt vector

		ExportDataAuto(&fatal_mp3_error, Data, offset, 4);
		ExportDataAuto(&Current_OUT_Pos, Data, offset, 4);
		ExportDataAuto(&Current_OUT_Size, Data, offset, 4);
		ExportDataAuto(&Track_Played, Data, offset, 1);
		ExportDataAuto(played_tracks_linear, Data, offset, 100);
		//ExportDataAuto(&Current_IN_Pos, Data, offset, 4)? // don't save this; bad things happen

		if(Version >= 9) offset += 5; // alignment for performance
	//}

#ifdef _DEBUG
	int desiredoffset = SEGACD_LENGTH_EX;
	assert(offset == desiredoffset);
	assert((offset&15) == 0); // also want this for alignment performance reasons
#endif
}

// gens64: SH2 PC / Base_PC / DS_PC in a state are host addresses of the build that wrote it (the
// official r341 and older gens64 builds) or SH2 addresses with Base_PC = 0 (gens64 since the 64-bit
// work). Either way PC - Base_PC is the SH2 address: rebase it on this build's fetch region of the
// saved Fetch_Start/Fetch_End (none: faulted, left unbased like the core leaves it).
static void Gens64_SH2_State_Rebase(SH2_CONTEXT *c)
{
	unsigned int base = c->Base_PC, pc = c->PC - base, ds = c->DS_PC ? c->DS_PC - base : 0, nb = 0;
	for (int i = 0; i < 0x100 && c->Fetch_Region[i].Fetch_Reg != 0xFFFFFFFF; i++)
		if (c->Fetch_Region[i].Low_Adr == c->Fetch_Start && c->Fetch_Region[i].High_Adr == c->Fetch_End)
		{
			nb = c->Fetch_Region[i].Fetch_Reg;
			break;
		}
	c->Base_PC = nb;
	c->PC = pc + nb;
	if (c->DS_PC) c->DS_PC = ds + nb;
}

int Import_32X(unsigned char *Data)
{
	unsigned int offset = 0;

	InBaseGenesis = 0;

	for(int contextNum=0; contextNum<2; contextNum++)
	{
		SH2_CONTEXT* context = (contextNum == 0) ? &M_SH2 : &S_SH2;

		ImportDataAuto(context->Cache, Data, offset, sizeof(context->Cache));
		ImportDataAuto(context->R, Data, offset, sizeof(context->R));
		ImportDataAuto(&context->SR, Data, offset, sizeof(context->SR));
		ImportDataAuto(&context->INT, Data, offset, sizeof(context->INT));
		ImportDataAuto(&context->GBR, Data, offset, sizeof(context->GBR));
		ImportDataAuto(&context->VBR, Data, offset, sizeof(context->VBR));
		ImportDataAuto(context->INT_QUEUE, Data, offset, sizeof(context->INT_QUEUE));
		ImportDataAuto(&context->MACH, Data, offset, sizeof(context->MACH));
		ImportDataAuto(&context->MACL, Data, offset, sizeof(context->MACL));
		ImportDataAuto(&context->PR, Data, offset, sizeof(context->PR));
		ImportDataAuto(&context->PC, Data, offset, sizeof(context->PC));
		ImportDataAuto(&context->Status, Data, offset, sizeof(context->Status));
		ImportDataAuto(&context->Base_PC, Data, offset, sizeof(context->Base_PC));
		ImportDataAuto(&context->Fetch_Start, Data, offset, sizeof(context->Fetch_Start));
		ImportDataAuto(&context->Fetch_End, Data, offset, sizeof(context->Fetch_End));
		ImportDataAuto(&context->DS_Inst, Data, offset, sizeof(context->DS_Inst));
		ImportDataAuto(&context->DS_PC, Data, offset, sizeof(context->DS_PC));
		ImportDataAuto(&context->Odometer, Data, offset, sizeof(context->Odometer));
		ImportDataAuto(&context->Cycle_TD, Data, offset, sizeof(context->Cycle_TD));
		ImportDataAuto(&context->Cycle_IO, Data, offset, sizeof(context->Cycle_IO));
		ImportDataAuto(&context->Cycle_Sup, Data, offset, sizeof(context->Cycle_Sup));
		Gens64_SH2_State_Rebase(context);
		if(Version >= 9) offset += 8; // alignment for performance
		ImportDataAuto(context->IO_Reg, Data, offset, sizeof(context->IO_Reg));
		ImportDataAuto(&context->DVCR, Data, offset, sizeof(context->DVCR));
		ImportDataAuto(&context->DVSR, Data, offset, sizeof(context->DVSR));
		ImportDataAuto(&context->DVDNTH, Data, offset, sizeof(context->DVDNTH));
		ImportDataAuto(&context->DVDNTL, Data, offset, sizeof(context->DVDNTL));
		ImportDataAuto(&context->DRCR0, Data, offset, sizeof(context->DRCR0));
		ImportDataAuto(&context->DRCR1, Data, offset, sizeof(context->DRCR1));
		ImportDataAuto(&context->DREQ0, Data, offset, sizeof(context->DREQ0));
		ImportDataAuto(&context->DREQ1, Data, offset, sizeof(context->DREQ1));
		ImportDataAuto(&context->DMAOR, Data, offset, sizeof(context->DMAOR));
		ImportDataAuto(&context->SAR0, Data, offset, sizeof(context->SAR0));
		ImportDataAuto(&context->DAR0, Data, offset, sizeof(context->DAR0));
		ImportDataAuto(&context->TCR0, Data, offset, sizeof(context->TCR0));
		ImportDataAuto(&context->CHCR0, Data, offset, sizeof(context->CHCR0));
		ImportDataAuto(&context->SAR1, Data, offset, sizeof(context->SAR1));
		ImportDataAuto(&context->DAR1, Data, offset, sizeof(context->DAR1));
		ImportDataAuto(&context->TCR1, Data, offset, sizeof(context->TCR1));
		ImportDataAuto(&context->CHCR1, Data, offset, sizeof(context->CHCR1));
		ImportDataAuto(&context->VCRDIV, Data, offset, sizeof(context->VCRDIV));
		ImportDataAuto(&context->VCRDMA0, Data, offset, sizeof(context->VCRDMA0));
		ImportDataAuto(&context->VCRDMA1, Data, offset, sizeof(context->VCRDMA1));
		ImportDataAuto(&context->VCRWDT, Data, offset, sizeof(context->VCRWDT));
		ImportDataAuto(&context->IPDIV, Data, offset, sizeof(context->IPDIV));
		ImportDataAuto(&context->IPDMA, Data, offset, sizeof(context->IPDMA));
		ImportDataAuto(&context->IPWDT, Data, offset, sizeof(context->IPWDT));
		ImportDataAuto(&context->IPBSC, Data, offset, sizeof(context->IPBSC));
		ImportDataAuto(&context->BARA, Data, offset, sizeof(context->BARA));
		ImportDataAuto(&context->BAMRA, Data, offset, sizeof(context->BAMRA));
		ImportDataAuto(context->WDT_Tab, Data, offset, sizeof(context->WDT_Tab));
		ImportDataAuto(&context->WDTCNT, Data, offset, sizeof(context->WDTCNT));
		ImportDataAuto(&context->WDT_Sft, Data, offset, sizeof(context->WDT_Sft));
		ImportDataAuto(&context->WDTSR, Data, offset, sizeof(context->WDTSR));
		ImportDataAuto(&context->WDTRST, Data, offset, sizeof(context->WDTRST));
		ImportDataAuto(context->FRT_Tab, Data, offset, sizeof(context->FRT_Tab));
		ImportDataAuto(&context->FRTCNT, Data, offset, sizeof(context->FRTCNT));
		ImportDataAuto(&context->FRTOCRA, Data, offset, sizeof(context->FRTOCRA));
		ImportDataAuto(&context->FRTOCRB, Data, offset, sizeof(context->FRTOCRB));
		ImportDataAuto(&context->FRTTIER, Data, offset, sizeof(context->FRTTIER));
		ImportDataAuto(&context->FRTCSR, Data, offset, sizeof(context->FRTCSR));
		ImportDataAuto(&context->FRTTCR, Data, offset, sizeof(context->FRTTCR));
		ImportDataAuto(&context->FRTTOCR, Data, offset, sizeof(context->FRTTOCR));
		ImportDataAuto(&context->FRTICR, Data, offset, sizeof(context->FRTICR));
		ImportDataAuto(&context->FRT_Sft, Data, offset, sizeof(context->FRT_Sft));
		ImportDataAuto(&context->BCR1, Data, offset, sizeof(context->BCR1));
		ImportDataAuto(&context->FRTCSR, Data, offset, sizeof(context->FRTCSR));
	}

	ImportDataAuto(_32X_Ram, Data, offset, sizeof(_32X_Ram));
	ImportDataAuto(_MSH2_Reg, Data, offset, sizeof(_MSH2_Reg));
	ImportDataAuto(_SSH2_Reg, Data, offset, sizeof(_SSH2_Reg));
	ImportDataAuto(_SH2_VDP_Reg, Data, offset, sizeof(_SH2_VDP_Reg));
	ImportDataAuto(_32X_Comm, Data, offset, sizeof(_32X_Comm));
	ImportDataAuto(&_32X_ADEN, Data, offset, sizeof(_32X_ADEN));
	ImportDataAuto(&_32X_RES, Data, offset, sizeof(_32X_RES));
	ImportDataAuto(&_32X_FM, Data, offset, sizeof(_32X_FM));
	ImportDataAuto(&_32X_RV, Data, offset, sizeof(_32X_RV));
	ImportDataAuto(&_32X_DREQ_ST, Data, offset, sizeof(_32X_DREQ_ST));
	ImportDataAuto(&_32X_DREQ_SRC, Data, offset, sizeof(_32X_DREQ_SRC));
	ImportDataAuto(&_32X_DREQ_DST, Data, offset, sizeof(_32X_DREQ_DST));
	ImportDataAuto(&_32X_DREQ_LEN, Data, offset, sizeof(_32X_DREQ_LEN));
	ImportDataAuto(_32X_FIFO_A, Data, offset, sizeof(_32X_FIFO_A));
	ImportDataAuto(_32X_FIFO_B, Data, offset, sizeof(_32X_FIFO_B));
	ImportDataAuto(&_32X_FIFO_Block, Data, offset, sizeof(_32X_FIFO_Block));
	ImportDataAuto(&_32X_FIFO_Read, Data, offset, sizeof(_32X_FIFO_Read));
	ImportDataAuto(&_32X_FIFO_Write, Data, offset, sizeof(_32X_FIFO_Write));
	ImportDataAuto(&_32X_MINT, Data, offset, sizeof(_32X_MINT));
	ImportDataAuto(&_32X_SINT, Data, offset, sizeof(_32X_SINT));
	ImportDataAuto(&_32X_HIC, Data, offset, sizeof(_32X_HIC));
	ImportDataAuto(&CPL_SSH2, Data, offset, sizeof(CPL_SSH2));
	ImportDataAuto(&CPL_MSH2, Data, offset, sizeof(CPL_MSH2));
	ImportDataAuto(&Cycles_MSH2, Data, offset, sizeof(Cycles_MSH2));
	ImportDataAuto(&Cycles_SSH2, Data, offset, sizeof(Cycles_SSH2));

	ImportDataAuto(&_32X_VDP, Data, offset, sizeof(_32X_VDP));
	if(Version >= 9) offset += 5; // alignment for performance
	ImportDataAuto(_32X_VDP_Ram, Data, offset, sizeof(_32X_VDP_Ram));
	ImportDataAuto(_32X_VDP_CRam, Data, offset, sizeof(_32X_VDP_CRam));

	ImportDataAuto(Set_SR_Table, Data, offset, sizeof(Set_SR_Table));
	ImportDataAuto(&Bank_SH2, Data, offset, sizeof(Bank_SH2));
	Bank_SH2 &= 3; // gens64 (25.12): the 32X bank of the ROM at 900000 (a broken state: out of the tables)

	ImportDataAuto(PWM_FIFO_R, Data, offset, sizeof(PWM_FIFO_R));
	ImportDataAuto(PWM_FIFO_L, Data, offset, sizeof(PWM_FIFO_L));
	ImportDataAuto(&PWM_RP_R, Data, offset, sizeof(PWM_RP_R));
	ImportDataAuto(&PWM_WP_R, Data, offset, sizeof(PWM_WP_R));
	ImportDataAuto(&PWM_RP_L, Data, offset, sizeof(PWM_RP_L));
	ImportDataAuto(&PWM_WP_L, Data, offset, sizeof(PWM_WP_L));
	ImportDataAuto(&PWM_Cycles, Data, offset, sizeof(PWM_Cycles));
	ImportDataAuto(&PWM_Cycle, Data, offset, sizeof(PWM_Cycle));
	ImportDataAuto(&PWM_Cycle_Cnt, Data, offset, sizeof(PWM_Cycle_Cnt));
	ImportDataAuto(&PWM_Int, Data, offset, sizeof(PWM_Int));
	ImportDataAuto(&PWM_Int_Cnt, Data, offset, sizeof(PWM_Int_Cnt));
	ImportDataAuto(&PWM_Mode, Data, offset, sizeof(PWM_Mode));
	ImportDataAuto(&PWM_Out_R, Data, offset, sizeof(PWM_Out_R));
	ImportDataAuto(&PWM_Out_L, Data, offset, sizeof(PWM_Out_L));

	if(Version >= 9) offset += 12; // alignment for performance
	ImportDataAuto(_32X_Rom, Data, offset, 1024); // just in case some of these bytes are not in fact read-only as was apparently the case with Sega CD games (1024 seems acceptably small)
	ImportDataAuto(_32X_MSH2_Rom, Data, offset, sizeof(_32X_MSH2_Rom));
	ImportDataAuto(_32X_SSH2_Rom, Data, offset, sizeof(_32X_SSH2_Rom));

	M68K_32X_Mode();
	_32X_Set_FB();
	M68K_Set_32X_Rom_Bank();

	//Recalculate_Palettes();
	for (int i = 0; i < 0x100; i++)
	{
		_32X_VDP_CRam_Ajusted[i] = _32X_Palette_16B[_32X_VDP_CRam[i]];
		_32X_VDP_CRam_Ajusted32[i] = _32X_Palette_32B[_32X_VDP_CRam[i]];
	}

#ifdef _DEBUG
	if(Version == LATEST_SAVESTATE_VERSION)
	{
		int desiredoffset = G32X_LENGTH_EX;
		assert(offset == desiredoffset);
		assert((offset&15) == 0); // also want this for alignment performance reasons
	}
#endif

	int len = G32X_LENGTH_EX;
	if(Version <= 8)
		len += G32X_V8_LENGTH_EX - G32X_LENGTH_EX;
	//else if(Version == 9) // in the future...
	//	len += G32X_V9_LENGTH_EX - G32X_LENGTH_EX;
	return len;
}


void Export_32X(unsigned char *Data)
{
	unsigned int offset = 0;

	InBaseGenesis = 0;

	for(int contextNum=0; contextNum<2; contextNum++)
	{
		SH2_CONTEXT* context = (contextNum == 0) ? &M_SH2 : &S_SH2;

		ExportDataAuto(context->Cache, Data, offset, sizeof(context->Cache));
		ExportDataAuto(context->R, Data, offset, sizeof(context->R));
		ExportDataAuto(&context->SR, Data, offset, sizeof(context->SR));
		ExportDataAuto(&context->INT, Data, offset, sizeof(context->INT));
		ExportDataAuto(&context->GBR, Data, offset, sizeof(context->GBR));
		ExportDataAuto(&context->VBR, Data, offset, sizeof(context->VBR));
		ExportDataAuto(context->INT_QUEUE, Data, offset, sizeof(context->INT_QUEUE));
		ExportDataAuto(&context->MACH, Data, offset, sizeof(context->MACH));
		ExportDataAuto(&context->MACL, Data, offset, sizeof(context->MACL));
		ExportDataAuto(&context->PR, Data, offset, sizeof(context->PR));
		// gens64: PC, Base_PC and DS_PC are host addresses: written as SH2 addresses (PC - Base_PC,
		// Base_PC 0), the form every build understands (see Gens64_SH2_State_Rebase)
		unsigned int statePC = context->PC - context->Base_PC, stateBase = 0;
		unsigned int stateDS = context->DS_PC ? context->DS_PC - context->Base_PC : 0;
		ExportDataAuto(&statePC, Data, offset, sizeof(statePC));
		ExportDataAuto(&context->Status, Data, offset, sizeof(context->Status));
		ExportDataAuto(&stateBase, Data, offset, sizeof(stateBase));
		ExportDataAuto(&context->Fetch_Start, Data, offset, sizeof(context->Fetch_Start));
		ExportDataAuto(&context->Fetch_End, Data, offset, sizeof(context->Fetch_End));
		ExportDataAuto(&context->DS_Inst, Data, offset, sizeof(context->DS_Inst));
		ExportDataAuto(&stateDS, Data, offset, sizeof(stateDS));
		ExportDataAuto(&context->Odometer, Data, offset, sizeof(context->Odometer));
		ExportDataAuto(&context->Cycle_TD, Data, offset, sizeof(context->Cycle_TD));
		ExportDataAuto(&context->Cycle_IO, Data, offset, sizeof(context->Cycle_IO));
		ExportDataAuto(&context->Cycle_Sup, Data, offset, sizeof(context->Cycle_Sup));
		if(Version >= 9) offset += 8; // alignment for performance
		ExportDataAuto(context->IO_Reg, Data, offset, sizeof(context->IO_Reg));
		ExportDataAuto(&context->DVCR, Data, offset, sizeof(context->DVCR));
		ExportDataAuto(&context->DVSR, Data, offset, sizeof(context->DVSR));
		ExportDataAuto(&context->DVDNTH, Data, offset, sizeof(context->DVDNTH));
		ExportDataAuto(&context->DVDNTL, Data, offset, sizeof(context->DVDNTL));
		ExportDataAuto(&context->DRCR0, Data, offset, sizeof(context->DRCR0));
		ExportDataAuto(&context->DRCR1, Data, offset, sizeof(context->DRCR1));
		ExportDataAuto(&context->DREQ0, Data, offset, sizeof(context->DREQ0));
		ExportDataAuto(&context->DREQ1, Data, offset, sizeof(context->DREQ1));
		ExportDataAuto(&context->DMAOR, Data, offset, sizeof(context->DMAOR));
		ExportDataAuto(&context->SAR0, Data, offset, sizeof(context->SAR0));
		ExportDataAuto(&context->DAR0, Data, offset, sizeof(context->DAR0));
		ExportDataAuto(&context->TCR0, Data, offset, sizeof(context->TCR0));
		ExportDataAuto(&context->CHCR0, Data, offset, sizeof(context->CHCR0));
		ExportDataAuto(&context->SAR1, Data, offset, sizeof(context->SAR1));
		ExportDataAuto(&context->DAR1, Data, offset, sizeof(context->DAR1));
		ExportDataAuto(&context->TCR1, Data, offset, sizeof(context->TCR1));
		ExportDataAuto(&context->CHCR1, Data, offset, sizeof(context->CHCR1));
		ExportDataAuto(&context->VCRDIV, Data, offset, sizeof(context->VCRDIV));
		ExportDataAuto(&context->VCRDMA0, Data, offset, sizeof(context->VCRDMA0));
		ExportDataAuto(&context->VCRDMA1, Data, offset, sizeof(context->VCRDMA1));
		ExportDataAuto(&context->VCRWDT, Data, offset, sizeof(context->VCRWDT));
		ExportDataAuto(&context->IPDIV, Data, offset, sizeof(context->IPDIV));
		ExportDataAuto(&context->IPDMA, Data, offset, sizeof(context->IPDMA));
		ExportDataAuto(&context->IPWDT, Data, offset, sizeof(context->IPWDT));
		ExportDataAuto(&context->IPBSC, Data, offset, sizeof(context->IPBSC));
		ExportDataAuto(&context->BARA, Data, offset, sizeof(context->BARA));
		ExportDataAuto(&context->BAMRA, Data, offset, sizeof(context->BAMRA));
		ExportDataAuto(context->WDT_Tab, Data, offset, sizeof(context->WDT_Tab));
		ExportDataAuto(&context->WDTCNT, Data, offset, sizeof(context->WDTCNT));
		ExportDataAuto(&context->WDT_Sft, Data, offset, sizeof(context->WDT_Sft));
		ExportDataAuto(&context->WDTSR, Data, offset, sizeof(context->WDTSR));
		ExportDataAuto(&context->WDTRST, Data, offset, sizeof(context->WDTRST));
		ExportDataAuto(context->FRT_Tab, Data, offset, sizeof(context->FRT_Tab));
		ExportDataAuto(&context->FRTCNT, Data, offset, sizeof(context->FRTCNT));
		ExportDataAuto(&context->FRTOCRA, Data, offset, sizeof(context->FRTOCRA));
		ExportDataAuto(&context->FRTOCRB, Data, offset, sizeof(context->FRTOCRB));
		ExportDataAuto(&context->FRTTIER, Data, offset, sizeof(context->FRTTIER));
		ExportDataAuto(&context->FRTCSR, Data, offset, sizeof(context->FRTCSR));
		ExportDataAuto(&context->FRTTCR, Data, offset, sizeof(context->FRTTCR));
		ExportDataAuto(&context->FRTTOCR, Data, offset, sizeof(context->FRTTOCR));
		ExportDataAuto(&context->FRTICR, Data, offset, sizeof(context->FRTICR));
		ExportDataAuto(&context->FRT_Sft, Data, offset, sizeof(context->FRT_Sft));
		ExportDataAuto(&context->BCR1, Data, offset, sizeof(context->BCR1));
		ExportDataAuto(&context->FRTCSR, Data, offset, sizeof(context->FRTCSR));
	}

	ExportDataAuto(_32X_Ram, Data, offset, sizeof(_32X_Ram));
	ExportDataAuto(_MSH2_Reg, Data, offset, sizeof(_MSH2_Reg));
	ExportDataAuto(_SSH2_Reg, Data, offset, sizeof(_SSH2_Reg));
	ExportDataAuto(_SH2_VDP_Reg, Data, offset, sizeof(_SH2_VDP_Reg));
	ExportDataAuto(_32X_Comm, Data, offset, sizeof(_32X_Comm));
	ExportDataAuto(&_32X_ADEN, Data, offset, sizeof(_32X_ADEN));
	ExportDataAuto(&_32X_RES, Data, offset, sizeof(_32X_RES));
	ExportDataAuto(&_32X_FM, Data, offset, sizeof(_32X_FM));
	ExportDataAuto(&_32X_RV, Data, offset, sizeof(_32X_RV));
	ExportDataAuto(&_32X_DREQ_ST, Data, offset, sizeof(_32X_DREQ_ST));
	ExportDataAuto(&_32X_DREQ_SRC, Data, offset, sizeof(_32X_DREQ_SRC));
	ExportDataAuto(&_32X_DREQ_DST, Data, offset, sizeof(_32X_DREQ_DST));
	ExportDataAuto(&_32X_DREQ_LEN, Data, offset, sizeof(_32X_DREQ_LEN));
	ExportDataAuto(_32X_FIFO_A, Data, offset, sizeof(_32X_FIFO_A));
	ExportDataAuto(_32X_FIFO_B, Data, offset, sizeof(_32X_FIFO_B));
	ExportDataAuto(&_32X_FIFO_Block, Data, offset, sizeof(_32X_FIFO_Block));
	ExportDataAuto(&_32X_FIFO_Read, Data, offset, sizeof(_32X_FIFO_Read));
	ExportDataAuto(&_32X_FIFO_Write, Data, offset, sizeof(_32X_FIFO_Write));
	ExportDataAuto(&_32X_MINT, Data, offset, sizeof(_32X_MINT));
	ExportDataAuto(&_32X_SINT, Data, offset, sizeof(_32X_SINT));
	ExportDataAuto(&_32X_HIC, Data, offset, sizeof(_32X_HIC));
	ExportDataAuto(&CPL_SSH2, Data, offset, sizeof(CPL_SSH2));
	ExportDataAuto(&CPL_MSH2, Data, offset, sizeof(CPL_MSH2));
	ExportDataAuto(&Cycles_MSH2, Data, offset, sizeof(Cycles_MSH2));
	ExportDataAuto(&Cycles_SSH2, Data, offset, sizeof(Cycles_SSH2));

	ExportDataAuto(&_32X_VDP, Data, offset, sizeof(_32X_VDP));
	if(Version >= 9) offset += 5; // alignment for performance
	ExportDataAuto(_32X_VDP_Ram, Data, offset, sizeof(_32X_VDP_Ram));
	ExportDataAuto(_32X_VDP_CRam, Data, offset, sizeof(_32X_VDP_CRam));

	ExportDataAuto(Set_SR_Table, Data, offset, sizeof(Set_SR_Table));
	ExportDataAuto(&Bank_SH2, Data, offset, sizeof(Bank_SH2));

	ExportDataAuto(PWM_FIFO_R, Data, offset, sizeof(PWM_FIFO_R));
	ExportDataAuto(PWM_FIFO_L, Data, offset, sizeof(PWM_FIFO_L));
	ExportDataAuto(&PWM_RP_R, Data, offset, sizeof(PWM_RP_R));
	ExportDataAuto(&PWM_WP_R, Data, offset, sizeof(PWM_WP_R));
	ExportDataAuto(&PWM_RP_L, Data, offset, sizeof(PWM_RP_L));
	ExportDataAuto(&PWM_WP_L, Data, offset, sizeof(PWM_WP_L));
	ExportDataAuto(&PWM_Cycles, Data, offset, sizeof(PWM_Cycles));
	ExportDataAuto(&PWM_Cycle, Data, offset, sizeof(PWM_Cycle));
	ExportDataAuto(&PWM_Cycle_Cnt, Data, offset, sizeof(PWM_Cycle_Cnt));
	ExportDataAuto(&PWM_Int, Data, offset, sizeof(PWM_Int));
	ExportDataAuto(&PWM_Int_Cnt, Data, offset, sizeof(PWM_Int_Cnt));
	ExportDataAuto(&PWM_Mode, Data, offset, sizeof(PWM_Mode));
	ExportDataAuto(&PWM_Out_R, Data, offset, sizeof(PWM_Out_R));
	ExportDataAuto(&PWM_Out_L, Data, offset, sizeof(PWM_Out_L));

	if(Version >= 9) offset += 12; // alignment for performance
	ExportDataAuto(_32X_Rom, Data, offset, 1024); // just in case some of these bytes are not in fact read-only as was apparently the case with Sega CD games (1024 seems acceptably small)
	ExportDataAuto(_32X_MSH2_Rom, Data, offset, sizeof(_32X_MSH2_Rom));
	ExportDataAuto(_32X_SSH2_Rom, Data, offset, sizeof(_32X_SSH2_Rom));

#ifdef _DEBUG
	int desiredoffset = G32X_LENGTH_EX;
	assert(offset == desiredoffset);
	assert((offset&15) == 0); // also want this for alignment performance reasons
#endif
}


// gens64 (20.12): the file of the game (.srm, .brm) beside the ROM / image ("Sonic.bin" -> "Sonic.srm" in
// its folder; an archive: in the archive's folder, named after the ROM inside) is used in place of the
// one in the SRAM / BRAM folder, and written there too; otherwise the folder's
// gens64 (20.12): netplay keeps its own SRAM / BRAM, "netplay/" in their folders, by the same names (the
// game of a netplay session: Save_Netplay; Free_Rom sets it from Save_Netplay_Next for the next game)
int Save_Netplay, Save_Netplay_Next;

static void game_file(char *Name, size_t size, const char *dir, const char *ext)
{
	if (Save_Netplay)
	{
		char ndir[1100];
		size_t l = strlen(dir);
		snprintf(ndir, sizeof(ndir), "%s%snetplay", dir, l && dir[l - 1] != '/' && dir[l - 1] != '\\' ? "/" : "");
		Core_Mkdir(ndir);
		strcat(ndir, "/");
		Rom_File_Name(Name, size, ndir, ext);
		return;
	}
	if (Rom_Logical_Name[0])
	{
		char rdir[1024];
		snprintf(rdir, sizeof(rdir), "%s", Rom_Logical_Name);
		char *bar = strchr(rdir, '|');
		if (bar)
			*bar = 0;
		char *slash = strrchr(rdir, '/'), *bslash = strrchr(rdir, '\\');
		if (bslash > slash)
			slash = bslash;
		if (slash)
		{
			slash[1] = 0;
			Rom_File_Name(Name, size, rdir, ext);
			if (FILE *f = fopen(Name, "rb"))
			{
				fclose(f);
				return;
			}
		}
	}
	Rom_File_Name(Name, size, dir, ext);
}

// gens64: no file of the game anywhere, but one in the archive of the ROM (beside it): its name (a
// temporary file, category "save"; Core_Release_Temp_Files("save", NULL) after reading), or 0
static int game_file_in_archive(char *Physical, const char *ext)
{
	if (Save_Netplay || !strchr(Rom_Logical_Name, '|'))
		return 0;
	char member[600];
	snprintf(member, sizeof(member), "%s%s", Rom_Name, ext);
	return Core_Obtain_Archive_Member(Rom_Logical_Name, member, Physical, "save");
}

int Load_SRAM(void)
{
	int bResult;
	FILE *SRAM_File;	// gens64: stdio instead of CreateFile/ReadFile
	char Name[2048];

	Core_Chdir(Gens_Path);

	memset(SRAM, 0, 64 * 1024);

	game_file(Name, sizeof(Name), SRAM_Dir, ".srm");
	
	SRAM_File = fopen(Name, "rb");

	if (SRAM_File == NULL)
	{
		// gens64: the .srm in the archive of the ROM (written to the SRAM folder from then on)
		char physical[1024];
		if (!game_file_in_archive(physical, ".srm") || (SRAM_File = fopen(physical, "rb")) == NULL)
			return 0;
		snprintf(Name, sizeof(Name), "%s (in the archive)", Rom_Logical_Name);
		bResult = (int) fread(SRAM, 1, 64 * 1024, SRAM_File);
		fclose(SRAM_File);
		Core_Release_Temp_Files("save", NULL);
		strcpy(Str_Tmp, "SRAM loaded from ");
		strcat(Str_Tmp, Name);
		Core_Info(Str_Tmp);
		return 1;
	}

	bResult = (int) fread(SRAM, 1, 64 * 1024, SRAM_File);

	fclose(SRAM_File);

	strcpy(Str_Tmp, "SRAM loaded from ");
	strcat(Str_Tmp, Name);
	Core_Info(Str_Tmp);

	return 1;
}
int Load_SRAMFromBuf(char *buf)
{
	strcpy((char *)SRAM,buf);
//	strcpy(Str_Tmp, "SRAM loaded from embedded movie data.");
	Core_Info(Str_Tmp);

	return 1;
}

/* gens64 (28.12): Tools > Clear SRAM / BRAM: the game's save files go (the .srm, with a Sega CD the .brm too) and
   the memories are blank; the caller powers the console on again. Returns how many files were deleted, -1 when a
   file could not be */
int Clear_Game_Saves(void)
{
	char Name[2048];
	int n = 0, bad = 0;
	Core_Chdir(Gens_Path);
	memset(SRAM, 0, 64 * 1024);
	game_file(Name, sizeof(Name), SRAM_Dir, ".srm");
	if (FILE *f = fopen(Name, "rb"))
	{
		fclose(f);
		if (remove(Name) == 0) n++; else bad = 1;
	}
	if (SegaCD_Started)
	{
		Format_Backup_Ram();
		game_file(Name, sizeof(Name), BRAM_Dir, ".brm");
		if (FILE *f = fopen(Name, "rb"))
		{
			fclose(f);
			if (remove(Name) == 0) n++; else bad = 1;
		}
	}
	return bad ? -1 : n;
}

int Save_SRAM(void)
{
	FILE *SRAM_File;	// gens64: stdio instead of CreateFile/WriteFile
	int bResult, size_to_save, i;
	char Name[2048];

	Core_Chdir(Gens_Path);

	i = (64 * 1024) - 1;
	while ((i >= 0) && (SRAM[i] == 0)) i--;

	if (i < 0) return 0;

	i++;

	size_to_save = 1;
	while (i > size_to_save) size_to_save <<= 1;

	game_file(Name, sizeof(Name), SRAM_Dir, ".srm");
	
	SRAM_File = fopen(Name, "wb");

	if (SRAM_File == NULL) return 0;
	
	bResult = (int) fwrite(SRAM, 1, size_to_save, SRAM_File);
	
	fclose(SRAM_File);

	strcpy(Str_Tmp, "SRAM saved in ");
	strcat(Str_Tmp, Name);
	Core_Info(Str_Tmp);

	return 1;
}


void S_Format_BRAM(unsigned char *buf, int maxBlocks)
{
	memset(buf, 0x5F, 11);

	buf[0x0F] = 0x40;

	int blocksFree = maxBlocks - 3;
	for(int i=0x10; i<0x18; i+=2)
	{
		buf[i] = (blocksFree & 0xFF00) >> 8;
		buf[i+1] = blocksFree & 0xFF;
	}

	sprintf((char *) &buf[0x20], "SEGA CD ROM");
	sprintf((char *) &buf[0x30], "RAM CARTRIDGE");

	buf[0x24] = 0x5F;
	buf[0x27] = 0x5F;

	buf[0x2C] = 0x01;

	buf[0x33] = 0x5F;
	buf[0x3D] = 0x5F;
	buf[0x3E] = 0x5F;
	buf[0x3F] = 0x5F;
}


void Format_Backup_Ram(void)
{
	memset(Ram_Backup, 0, 0x2000); // Modif N. -- changed the numbers here to hex to make it easier to see what's going on

	S_Format_BRAM(&Ram_Backup[0x2000-0x40], 0x2000 >> 6);

	memset(Ram_Backup_Ex, 0, sizeof(Ram_Backup_Ex));

	if(BRAM_Ex_State & 0x100)
		S_Format_BRAM(&Ram_Backup_Ex[(0x2000 << BRAM_Ex_Size) - 0x40], (0x2000 << BRAM_Ex_Size) >> 6); // Modif N. -- added this to get closer to the actual formatting, so that fewer games will require you to format the RAM from the BIOS before playing them
}

//void Resize_Backup_Ram_Footer(int BRAM_Ex_Size_Old, int BRAM_Ex_Size_New)
//{
//}

int Load_BRAM(void)
{
	char Name[2048];

	Format_Backup_Ram();

	Core_Chdir(Gens_Path);

	game_file(Name, sizeof(Name), BRAM_Dir, ".brm");
	FILE *f = fopen(Name, "rb");
	if (f)
	{
		fclose(f);
		return Load_BRAM_File(Name);
	}
	// gens64: the .brm in the archive of the image (written to the BRAM folder from then on)
	char physical[1024];
	if (!game_file_in_archive(physical, ".brm"))
		return 0;
	int r = Load_BRAM_File(physical);
	Core_Release_Temp_Files("save", NULL);
	return r;
}

// gens64: the Backup RAM from a .brm (File > Load BRAM... too: Format_Backup_Ram first there)
int Load_BRAM_File(const char *Name)
{
	FILE *BRAM_File;	// gens64: stdio instead of CreateFile/ReadFile
	int bResult;

	BRAM_File = fopen(Name, "rb");

	if (BRAM_File == NULL) return 0;

	bResult = (int) fread(Ram_Backup, 1, 8 * 1024, BRAM_File);
	if(BRAM_Ex_State & 0x100)
		bResult = (int) fread(Ram_Backup_Ex, 1, (8 << BRAM_Ex_Size) * 1024, BRAM_File);

	fclose(BRAM_File);

	strcpy(Str_Tmp, "BRAM loaded from ");
	strcat(Str_Tmp, Name);
	Core_Info(Str_Tmp);

	return 1;
}


int Save_BRAM(void)
{
	char Name[2048];

	Core_Chdir(Gens_Path);

	game_file(Name, sizeof(Name), BRAM_Dir, ".brm");
	return Save_BRAM_File(Name);
}

// gens64: the Backup RAM to a .brm (File > Save BRAM As... too)
int Save_BRAM_File(const char *Name)
{
	FILE *BRAM_File;	// gens64: stdio instead of CreateFile/WriteFile
	int bResult;

	// gens64: without the Backup RAM Cart the part of the file after the 8 KB of the system (the saves
	// of a cart used before) is kept as it was, not cut off
	static unsigned char tail[(8 << 7) * 1024];
	size_t tail_len = 0;
	if (!(BRAM_Ex_State & 0x100) && (BRAM_File = fopen(Name, "rb")) != NULL)
	{
		if (fseek(BRAM_File, 8 * 1024, SEEK_SET) == 0)
			tail_len = fread(tail, 1, sizeof(tail), BRAM_File);
		fclose(BRAM_File);
	}

	BRAM_File = fopen(Name, "wb");

	if (BRAM_File == NULL) return 0;
	
	bResult = (int) fwrite(Ram_Backup, 1, 8 * 1024, BRAM_File);
	if(BRAM_Ex_State & 0x100)
		bResult = (int) fwrite(Ram_Backup_Ex, 1, (8 << BRAM_Ex_Size) * 1024, BRAM_File);
	else if (tail_len)
		fwrite(tail, 1, tail_len, BRAM_File);
	
	fclose(BRAM_File);

	strcpy(Str_Tmp, "BRAM saved in ");
	strcat(Str_Tmp, Name);
	Core_Info(Str_Tmp);

	return 1;
}

