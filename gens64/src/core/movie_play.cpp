// gens64: starting the playback of a movie (docs/core-split.md). Moved from G_main.cpp into the core:
// LoadSubMovie, PlaySubMovie, PutSubMovieErrorInStr_Tmp, BeginMoviePlayback, and Core_Play_Movie (the part
// of GensPlayMovie that loads a GMV by name). The movie dialogs and the questions asked before playing
// stay in the interface (G_main.cpp: GensPlayMovie, PlayMovieProc).
#include <stdio.h>
#include "megasd_cd.h"	// gens64 (25.12)
#include <string.h>
#include <errno.h>
#include "gens.h"
#include "Rom.h"
#include "movie.h"
#include "movie_play.h"
#include "save.h"
#include "Mem_M68k.h"
#include "vdp_io.h"
#include "io.h"
#include "cd_sys.h"
#include "luascript.h"
#include "hashlog.h"
#include "core_host.h"
#include "core_state.h"

extern "C" void Gens64_Clear_SRAM(void);	// Mem_M68k_asm.c
extern "C" int g_dontResetAudioCache;		// cd_file.c

typeMovie SubMovie;
int PlayMovieCanceled = 1;	// Modif

const char* PathWithoutPrefixDotOrSlash(const char* path)
{
	while(*path &&
	  ((*path == '.' && (path[1] == '\\' || path[1] == '/')) ||
	  *path == '\\' || *path == '/' || *path == ' '))
		path++;
	return path;
}

int LoadSubMovie(char* filename)
{
	// make the filename absolute before loading
	if(filename[0] && !CORE_PATH_ABSOLUTE(filename))	// gens64: was filename[1] != ':'
	{
		char tempFile [1024], curDir [1024];
		strncpy(tempFile, filename, 1024);
		tempFile[1023] = 0;
		const char* tempFilePtr = PathWithoutPrefixDotOrSlash(tempFile);
		if(!*tempFilePtr || !CORE_PATH_ABSOLUTE(tempFilePtr))
			strcpy(curDir, Gens_Path); // note: this should definitely not use Movie_Dir, since it only happens when Movie_Dir fails to provide an absolute path or has been temporarily overridden
		else
			curDir[0] = 0;
		_snprintf(filename, 1024, "%s%s", curDir, tempFilePtr);
	}

	int gmiRV = GetMovieInfo(filename,&SubMovie);

	if(gmiRV < 0)
		SubMovie.Ok = 0;

	if(!SubMovie.Ok)
	{
		bool wasClearSRAM = SubMovie.ClearSRAM;
		memset(&SubMovie, 0, sizeof(typeMovie));
		SubMovie.ClearSRAM = wasClearSRAM;
	}

	return gmiRV;
}

void PlaySubMovie()
{
	if(SubMovie.Ok)
	{
		if(MainMovie.Status) //Modif N - make sure to close existing movie, if any
			CloseMovieFile(&MainMovie);
		MainMovie.Status=0;
		CopyMovie(&SubMovie,&MainMovie);

		if(!Core_File_Writable(MainMovie.PhysicalFileName))	// gens64: was GetFileAttributes & READONLY (also true for a missing file)
			MainMovie.ReadOnly = 2;

		//UpthAdd - Load Controller Settings from Movie File
		if (MainMovie.TriplePlayerHack) {
			Controller_1_Type |= 0x10;
			Controller_1B_Type &= ~1;
			Controller_1C_Type &= ~1;
		}
		else Controller_1_Type &= ~0x30;	// gens64: 0x20 = 4 way play
		Controller_2_Type &= ~0x10;
		if (MainMovie.PlayerConfig[0]==3) Controller_1_Type &= ~1;
		if (MainMovie.PlayerConfig[0]==6) Controller_1_Type |= 1;
		if (MainMovie.PlayerConfig[1]==3) Controller_2_Type &= ~1;
		if (MainMovie.PlayerConfig[1]==6) Controller_2_Type |= 1;
		Track1_FrameCount = MainMovie.LastFrame;
		Track2_FrameCount = MainMovie.LastFrame;
		Track3_FrameCount = MainMovie.LastFrame;
		Make_IO_Table();
		MainMovie.Status=MOVIE_PLAYING;
		PlayMovieCanceled=0;
	}
}

void PutSubMovieErrorInStr_Tmp(int gmiRV, const char* filename, char* header)
{
	if(!SubMovie.Ok)
	{
		switch(gmiRV)
		{
		case -1:
			{
				int err = errno;
				if(err == EINVAL)
					sprintf(Str_Tmp, "ERROR: File \"%s\" failed to load because: user cancelled or denied.", filename);
				else if(err == EMFILE)
					sprintf(Str_Tmp, "ERROR: File \"%s\" failed to load because: %s (%d).", filename, strerror(err), _getmaxstdio()); // can be triggered by a bug in one of the Visual Studio service packs that only happens in Debug configuration
				else
					sprintf(Str_Tmp, "ERROR: File \"%s\" failed to load because: %s.", filename, strerror(err));
			}
			break;
		case -2:
			sprintf(Str_Tmp, "ERROR: File \"%s\" is less than 64 bytes and thus cannot be a GMV.", filename);
			break;
		case -3:
			{
				for(int i = 0; i < 15; i++)
					if(!header[i])
						memmove(header+i,header+i+1,strlen(header+i+1)+1);	// gens64: overlapping (strcpy: undefined)
				sprintf(Str_Tmp, "ERROR: File \"%s\" starts with \"%s\" instead of \"Gens Movie\" and thus cannot be a GMV.", filename, header);
			}
			break;
		default:
			sprintf(Str_Tmp, "ERROR: File \"%s\" not loaded (reason unknown).", filename);
			break;
		}
	}
	else
	{
		sprintf(Str_Tmp, "ERROR: Problem loading savestate.");
	}
}

void BeginMoviePlayback()
{
	if(OpenMovieFile(&MainMovie)==0)
	{
		Core_Info_L("Error opening file", "Error opening file");
		MainMovie.Status=0;
		return;
	}

	struct Temp { Temp() {Core_Lua_Enable_Stop(false);} ~Temp() {Core_Lua_Enable_Stop(true);}} dontStopScriptsHere;

	// gens64: a movie plays with the 68000 speed and RAM it was recorded with
	if (MainMovie.Status == MOVIE_PLAYING &&
		(MainMovie.M68KSpeed != M68K_Speed_Setting || MainMovie.Ram2MB != Ram_2MB_Setting))
		Gens64_Set_M68K_Settings(MainMovie.M68KSpeed, MainMovie.Ram2MB, false);

	FrameCount=0;
	LagCount = 0;
	LagCountPersistent = 0;
	frameSearchFrames = -1; frameSearchInitialized = false;
	if(MainMovie.UseState)
	{
		extern bool g_disableStatestateWarnings;
		bool w = g_disableStatestateWarnings;
		g_disableStatestateWarnings = true;	// gens64 (28.12): the movie's own start state: no desync warning
		if(MainMovie.Status==MOVIE_PLAYING)
		{
			int t=MainMovie.ReadOnly;
			MainMovie.ReadOnly = 1;
			Load_State(MainMovie.StateName);
			MainMovie.ReadOnly = t;
		}
		else
		{
			Load_State(MainMovie.StateName);
		}
		g_disableStatestateWarnings = w;
		if(MainMovie.Status==MOVIE_RECORDING)
		{
			Str_Tmp[0] = 0;
			Get_State_File_Name(Str_Tmp);
			Save_State(Str_Tmp);
		}
	}
	else
	{
		// Modif N. reload currently-loaded ROM (more thorough than a Reset, apparently necessary) and clear out SRAM and BRAM
		int wasPaused = Paused;
		if (Genesis_Started)
		{
			if (MegaSD_CD_On)
				Reload_Rom_CD();	// gens64 (25.12): the cartridge with the MegaSD's disc again
			else
			Pre_Load_Rom(NULL,Recent_Rom[0]);
			Core_Info_L("Genesis reseted", "Genesis reset");
            if(MainMovie.ClearSRAM) Gens64_Clear_SRAM(); // gens64: FF for flash/EEPROM saves
		}
		else if (_32X_Started && !SegaCD_Started)
		{
			Pre_Load_Rom(NULL, Recent_Rom[0]);
			Core_Info_L("32X reseted", "32X reset");
            if(MainMovie.ClearSRAM) memset(SRAM, 0, sizeof(SRAM));
		}
		else if (SegaCD_Started)
		{
			g_dontResetAudioCache = 1;
			if (SegaCD_Mode1)
				Reload_Rom_CD();	// gens64: the cartridge with its Sega CD image again
			else if(CD_Load_System == CDROM_)
			{
				Core_Message("Playback Warning", "Warning: You are running from a mounted CD. To prevent desyncs, it is recommended you run the game from a CUE or ISO file instead.");
				Reset_SegaCD();
			}
			else
			{
				CD32X_Force = CD32X_Mode;	// gens64: the 32X as it was (24.12)
				CD32X_Force_Ram = CD32X_RamCart;
				Pre_Load_Rom(NULL, Recent_Rom[0]);
			}
			g_dontResetAudioCache = 0;
			Core_Info_L("SegaCD reseted", "SegaCD reset");
            if(MainMovie.ClearSRAM) { if (SegaCD_Mode1) Gens64_Clear_SRAM(); else memset(SRAM, 0, sizeof(SRAM)); }
			if(MainMovie.ClearSRAM) Format_Backup_Ram();
		}
		Paused = wasPaused; 
	}
	if(MainMovie.Status==MOVIE_PLAYING && MainMovie.UseState!=0)
	{
		if(CPU_Mode)
			sprintf(Str_Tmp, "Playing from savestate. %d frames. %d rerecords. %d min %2.2f s",MainMovie.LastFrame,MainMovie.NbRerecords,MainMovie.LastFrame/50/60,(MainMovie.LastFrame%3000)/60.0);
		else
			sprintf(Str_Tmp, "Playing from savestate. %d frames. %d rerecords. %d min %2.2f s",MainMovie.LastFrame,MainMovie.NbRerecords,MainMovie.LastFrame/60/60,(MainMovie.LastFrame%3600)/60.0);
	}
	else if(MainMovie.Status==MOVIE_PLAYING && MainMovie.UseState==0)
	{
		if(CPU_Mode)
			sprintf(Str_Tmp, "Playing from reset. %d frames. %d rerecords. %d min %2.2f s",MainMovie.LastFrame,MainMovie.NbRerecords,MainMovie.LastFrame/50/60,(MainMovie.LastFrame%3000)/60.0);
		else
			sprintf(Str_Tmp, "Playing from reset. %d frames. %d rerecords. %d min %2.2f s",MainMovie.LastFrame,MainMovie.NbRerecords,MainMovie.LastFrame/60/60,(MainMovie.LastFrame%3600)/60.0);
	}
	else
		sprintf(Str_Tmp, "Resuming recording from savestate. Frame %d.",FrameCount);
	Core_Info(Str_Tmp);
	Core_Menu_Changed();
	Core_Lua_Event(LUACALL_ONSTART);
}

// gens64: the movie by name: GensPlayMovie without its dialogs. Returns NULL when it plays, otherwise
// the error (in Str_Tmp). A ROM must be loaded.
const char* Core_Play_Movie(const char* filename)
{
	char tempfilename [1024];
	strncpy(tempfilename, filename, 1024);
	tempfilename[1023] = 0;

	int gmiRV = LoadSubMovie(tempfilename);
	Gens64_SelectMovieState(&SubMovie, tempfilename); // gens64: play "from savestate" movies from the command line too
	if(SubMovie.Ok!=0 && (SubMovie.UseState==0 || SubMovie.StateOk!=0) && (SubMovie.StateRequired==0 || SubMovie.StateOk!=0))
	{
		SubMovie.ClearSRAM = true;
		SubMovie.ReadOnly = 1;
		PlaySubMovie();
		return NULL;
	}
	char header [16];
	memcpy(header, SubMovie.Header, 16);
	header[15] = 0;

	PutSubMovieErrorInStr_Tmp(gmiRV, filename, header);
	return Str_Tmp;
}
