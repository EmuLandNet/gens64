#ifndef _WIN32	/* gens64: the MSVC C runtime names (core_posix.c) */
char *_strupr(char *s);
int _stricmp(const char *a, const char *b);
#endif
#include <stdio.h>
#include "core_host.h"	/* gens64: no Windows API in the core */
#include "cd_sys.h"
#include "cd_file.h"
#include "cd_chd.h"
#include "lc89510.h"
#include "cdda_dec.h"
#include "star_68k.h"
#include "rom.h"
#include "mem_S68K.h"
#include <string.h>

struct _file_track Tracks[100];

char cp_buf[2560];
char Track_Played;

// Modif N. -- added for cue file support
_scd_toc g_cuefile_TOC;
char g_cuefile_TOC_filenames [100] [1024] = {{0}};
int g_cuefile_TOC_filetype [100] = {0};
int g_cuefile_TOC_pregap [100] = {0};
signed char g_cuefile_loop [100];	// gens64 (25.12): MegaSD "REM LOOP [n]" 1 / "REM NOLOOP" -1 of each track, 0 none
int g_cuefile_loop_offset [100];	// gens64: the sectors of "REM LOOP n"
int g_cuefile_megasd;	// gens64: the .cue has MegaSD commands	// gens64: PREGAP of the track in sectors, -1 if none (WAV tracks)

/* gens64: WAV audio tracks, as Genesis Plus GX: 16-bit stereo 44.1 kHz PCM,
   played sector by sector like BINARY audio (2352 bytes = 588 samples per sector), exact length in
   the TOC. Returns the length in sectors and the offset of the data chunk, or 0 if not usable. */
static int Wav_Open(FILE *f, int *data_offset)
{
	unsigned char h[12], c[8], fmt[16];
	int pos = 12, fmt_ok = 0;
	if (!f || fseek(f, 0, SEEK_SET) || fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
		return 0;
	for (;;)
	{
		unsigned int len;
		if (fseek(f, pos, SEEK_SET) || fread(c, 1, 8, f) != 8)
			return 0;
		len = c[4] | c[5] << 8 | c[6] << 16 | (unsigned int)c[7] << 24;
		if (!memcmp(c, "fmt ", 4) && len >= 16 && fread(fmt, 1, 16, f) == 16)
		{
			/* PCM, 2 channels, 44100 Hz, 16 bits */
			fmt_ok = fmt[0] == 1 && fmt[1] == 0 && fmt[2] == 2 && fmt[3] == 0 &&
				(fmt[4] | fmt[5] << 8 | fmt[6] << 16 | fmt[7] << 24) == 44100 && fmt[14] == 16;
		}
		else if (!memcmp(c, "data", 4))
		{
			if (!fmt_ok)
				return 0;
			*data_offset = pos + 8;
			return (int)((len + 2351) / 2352);
		}
		pos += 8 + len + (len & 1);
	}
}

int g_dontResetAudioCache = 0;
extern char played_tracks_linear [105]; // added for synchronous MP3 code


int FILE_Init(void)
{
	Unload_ISO();

	return 0;
}


void FILE_End(void)
{
	Unload_ISO();
}

// Modif N. -- added helper function for manipulating MSF times
void AddToMSF(_msf* MSF, int lba, int m, int s, int f)
{
	// careful not to do the math directly in the MSF struct
	// because we need to be able to handle intermediate results that don't fit in an unsigned char
	m += (int)MSF->M + lba / (60 * 75);
	s += (int)MSF->S + (lba / 75) % 60;
	f += (int)MSF->F + lba % 75;

	// carry over the frames into the seconds
	while(f < 0) // negative carryover
	{
		f += 75;
		s--;
	}
	s += f / 75; // positive carryover
	f %= 75;
	
	// carry over the seconds into the minutes
	while(s < 0) // negative carryover
	{
		s += 60;
		m--;
	}
	m += s / 60; // positive carryover
	s %= 60;

	// output result
	MSF->M = m;
	MSF->S = s;
	MSF->F = f;
} 

// Modif N. -- added helper function for making a filename in (or relative to) the same directory as some other filename we have
void MakeFilename(char* filenameWithPath, int bufferSize, const char* otherFileInDirectory, const char* desiredFilename)
{
	if(*desiredFilename && CORE_PATH_ABSOLUTE(desiredFilename))	/* gens64: was [1] == ':' */
		filenameWithPath[0] = 0; // don't fool around if the desired filename is absolute
	else // truncate after last directory separator:
	{
		char* lastSlash;
		strncpy(filenameWithPath, otherFileInDirectory, bufferSize);
		filenameWithPath[bufferSize-1] = '\0';
		lastSlash = strrchr(filenameWithPath, '\\');
		{
			char* lastSlash2 = strrchr(filenameWithPath, '/');
			if(lastSlash2 > lastSlash)
				lastSlash = lastSlash2;
		}
		if(lastSlash)
			lastSlash[1] = 0;
	}
	strncat(filenameWithPath, desiredFilename, bufferSize - strlen(filenameWithPath) - 1);
}


int Load_ISO(char *buf, char *iso_name)
{
	int i, num_track, Cur_LBA=0, Max_LBA=0, LBA_Deficit=0; // Modif N.
	int no_header = 0;	// gens64: a disc without the Sega CD header
	FILE *tmp_file;
	char tmp_name[1024], tmp_ext[10];
	char exts[40][16] = {
		"%02d.mp3", " %02d.mp3", "-%02d.mp3", "_%02d.mp3", " - %02d.mp3",
		"%d.mp3", " %d.mp3", "-%d.mp3", "_%d.mp3", " - %d.mp3",
		"%02d.wav", " %02d.wav", "-%02d.wav", "_%02d.wav", " - %02d.wav",
		"%d.wav", " %d.wav", "-%d.wav", "_%d.wav", " - %2d.wav",
		"%02d.ogg", " %02d.ogg", "-%02d.ogg", "_%02d.ogg", " - %02d.ogg",	/* gens64: Ogg Vorbis and FLAC, as WAV */
		"%d.ogg", " %d.ogg", "-%d.ogg", "_%d.ogg", " - %d.ogg",
		"%02d.flac", " %02d.flac", "-%02d.flac", "_%02d.flac", " - %02d.flac",
		"%d.flac", " %d.flac", "-%d.flac", "_%d.flac", " - %d.flac"};
	
	Unload_ISO();

	if (Detect_Format_Raw(iso_name) == SEGACD_IMAGE + 1) Tracks[0].Type = TYPE_BIN;
	else if (Detect_Format_Raw(iso_name) == SEGACD_IMAGE) Tracks[0].Type = TYPE_ISO;
	else
	{
		/* gens64 (24.12): a data disc without the Sega CD header (no "SEGADISCSYSTEM"): a disc read by a
		   cartridge in mode 1 (Doom CD32X Fusion: a plain ISO 9660 image): by its sectors (a raw one
		   starts with the sync bytes 00 FF x 10 00), else by its size */
		unsigned char sync[12];
		static const unsigned char ref[12] = { 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0 };
		FILE *f = fopen(iso_name, "rb");
		size_t n = 0;
		long size = Core_File_Size(iso_name);
		if (f)
		{
			n = fread(sync, 1, 12, f);
			fclose(f);
		}
		if (n == 12 && !memcmp(sync, ref, 12) && size % 2352 == 0)
			Tracks[0].Type = TYPE_BIN;
		else if (CD_Load_System == FILE_CUE && g_cuefile_TOC.Tracks[0].Type == 0)
			Tracks[0].Type = TYPE_BIN;	// gens64 (25.12): a music CD (one BINARY file, audio tracks only: the Mode 1 hacks)
		else if (size > 0 && size % 2048 == 0)
			Tracks[0].Type = TYPE_ISO;
		else
			return -2;
		no_header = 1;
	}

	Tracks[0].Length = Core_File_Size(iso_name);

	if (Tracks[0].Type == TYPE_ISO) Tracks[0].Length >>= 11;	// size in sectors
	else Tracks[0].Length /= 2352;								// size in sectors

	Tracks[0].F = fopen(iso_name, "rb");

	if (Tracks[0].F == NULL)
	{
		Tracks[0].Type = 0;
		Tracks[0].Length = 0;
		return -1;
	}

	if (Tracks[0].Type == TYPE_ISO) fseek(Tracks[0].F, 0x100, SEEK_SET);
	else fseek(Tracks[0].F, 0x110, SEEK_SET);

	fread(buf, 1, 0x200, Tracks[0].F);
	if (no_header)
		memset(buf, 0, 0x200);	// gens64 (25.12): no header (a music CD, a plain ISO): the region of the BIOS by Country, as without a disc
	fseek(Tracks[0].F, 0, SEEK_SET);

	SCD.TOC.First_Track = 1;

	SCD.TOC.Tracks[0].Num = 1;
	SCD.TOC.Tracks[0].Type = 1;				// DATA

	SCD.TOC.Tracks[0].MSF.M = 0;
	SCD.TOC.Tracks[0].MSF.S = 2;
	SCD.TOC.Tracks[0].MSF.F = 0;

#ifdef DEBUG_CD
	fprintf(debug_SCD_file, "\nTrack 0 - %02d:%02d:%02d ", SCD.TOC.Tracks[0].MSF.M, SCD.TOC.Tracks[0].MSF.S, SCD.TOC.Tracks[0].MSF.F);
	if (SCD.TOC.Tracks[0].Type) fprintf(debug_SCD_file, "DATA\n");
	else fprintf(debug_SCD_file, "AUDIO\n");
#endif

	if(!g_dontResetAudioCache)
	{
		// Modif N.
		//Cur_LBA = Tracks[0].Length;				// Size in sectors
		Max_LBA = Tracks[0].Length;
		Cur_LBA = 0;

		strcpy(tmp_name, iso_name);

		// Modif N. -- added for cue file loading support
		if(CD_Load_System == FILE_CUE)
		{
			memcpy(&SCD.TOC, &g_cuefile_TOC, sizeof(g_cuefile_TOC));

			for(i = 0; i < 100; i++)
			{
				if(*g_cuefile_TOC_filenames[i] && g_cuefile_TOC.Tracks[i].Type == 0) // audio track from some file
				{
					Tracks[i].Type = g_cuefile_TOC_filetype[i];

					switch(g_cuefile_TOC_filetype[i])
					{
					case TYPE_ISO:
					case TYPE_BIN:
						{
							int j = i - 1, Prev_LBA;
							Cur_LBA = MSF_to_LBA(&SCD.TOC.Tracks[i].MSF);
							if(i > 0) // gens64 (25.12): the first track audio (a music CD) has no track before it (j was not set)
							{
							Prev_LBA = MSF_to_LBA(&SCD.TOC.Tracks[j].MSF);
							if(Tracks[j].Type == TYPE_ISO || Tracks[j].Type == TYPE_BIN)
							{
								if(Cur_LBA > Prev_LBA) // fill in length of previous audio track
								{
									Tracks[j].Length = Cur_LBA - Prev_LBA;
								}
								else // wrong order, deal with it
								{
									Tracks[j].Length = MSF_to_LBA(&g_cuefile_TOC.Tracks[i].MSF) - MSF_to_LBA(&g_cuefile_TOC.Tracks[j].MSF);
									LBA_Deficit = Prev_LBA - Cur_LBA + Tracks[j].Length;
								}
							}
							else // for MP3 we already know how long it should be, so correct our starting position instead
							{
								int Expected_LBA = Prev_LBA + Tracks[j].Length;
								LBA_Deficit += Expected_LBA - Cur_LBA;
							}
							}
							if(LBA_Deficit)
							{
								_scd_track* track = &SCD.TOC.Tracks[i];
								AddToMSF(&track->MSF, LBA_Deficit, 0,0,0);
								Cur_LBA += LBA_Deficit;
							}

							{
								tmp_file = fopen(g_cuefile_TOC_filenames[i], "rb");
								if(tmp_file)
									Tracks[i].F = tmp_file;
								else
									Tracks[i].F = Tracks[0].F;

								strncpy(Tracks[i].filename, g_cuefile_TOC_filenames[i], 512);
								Tracks[i].filename[511] = 0;
							}
						}
						break;
					case TYPE_MP3:
					case TYPE_WAV:
					case TYPE_OGG:	/* gens64 */
					case TYPE_FLAC:
						{
							float fs;

							tmp_file = fopen(g_cuefile_TOC_filenames[i], "rb");
							int wav_len = 0, wav_offset = 0;
							if(tmp_file && g_cuefile_TOC_filetype[i] != TYPE_MP3) // gens64: WAV, Ogg Vorbis and FLAC tracks: exact length
							{
								if(g_cuefile_TOC_filetype[i] == TYPE_WAV)
									wav_len = Wav_Open(tmp_file, &wav_offset);
								else
									wav_len = CDDA_Length(tmp_file, g_cuefile_TOC_filetype[i]);
								if(!wav_len)
								{
									fclose(tmp_file);
									tmp_file = (FILE *)1;	/* (for the message) */
								}
							}
							if(tmp_file == (FILE *)1)
								tmp_file = NULL, wav_offset = -1;
							if(tmp_file)
							{
								fs = (float) Core_File_Size(g_cuefile_TOC_filenames[i]);	// used to calculate length

								Tracks[i].F = tmp_file;

								strncpy(Tracks[i].filename, g_cuefile_TOC_filenames[i], 512);
								Tracks[i].filename[511] = 0;

								// gens64: PREGAP of a WAV track after an audio track
								if(wav_len && i && g_cuefile_TOC_pregap[i] > 0 && !(g_cuefile_TOC_filetype[i-1] == TYPE_ISO || g_cuefile_TOC_filetype[i-1] == TYPE_BIN))
									Cur_LBA += g_cuefile_TOC_pregap[i];

								LBA_to_MSF(Cur_LBA, &(SCD.TOC.Tracks[i].MSF));

								// if the last track was binary, give it room by advancing to the start of the next binary track
								if(!i || (g_cuefile_TOC_filetype[i-1] == TYPE_ISO || g_cuefile_TOC_filetype[i-1] == TYPE_BIN))
								{
									int j;
									for(j = i+1; g_cuefile_TOC_filetype[j] != TYPE_ISO && g_cuefile_TOC_filetype[j] != TYPE_BIN && j <= 99 && j <= SCD.TOC.Last_Track; j++);
									if(j <= 99 && j <= SCD.TOC.Last_Track && *g_cuefile_TOC_filenames[j])
									{
										SCD.TOC.Tracks[i].MSF = SCD.TOC.Tracks[j].MSF;
									}
									else if(wav_len && g_cuefile_TOC_pregap[i] >= 0)
									{
										// gens64: WAV track after the data track: its PREGAP (usually 2 s)
										LBA_to_MSF(Max_LBA, &SCD.TOC.Tracks[i].MSF);
										AddToMSF(&SCD.TOC.Tracks[i].MSF, LBA_Deficit + g_cuefile_TOC_pregap[i], 0,0,0);
									}
									else
									{
										LBA_to_MSF(Max_LBA, &SCD.TOC.Tracks[i].MSF);
										AddToMSF(&SCD.TOC.Tracks[i].MSF, LBA_Deficit, 0,2,0);
									}
									Cur_LBA = MSF_to_LBA(&SCD.TOC.Tracks[i].MSF);
								}

								if(wav_len)
								{
									// gens64: WAV, Ogg Vorbis or FLAC file, exact length
									Tracks[i].Type = g_cuefile_TOC_filetype[i];
									Tracks[i].Wav_Offset = wav_offset;
									Tracks[i].Length = wav_len;
									Cur_LBA += Tracks[i].Length;
								}
								else
								{
									// MP3 File
									Tracks[i].Type = TYPE_MP3;
									fs /= (float) (MP3_Get_Bitrate(Tracks[i].F) >> 3);
									fs *= 75;
									Tracks[i].Length = (int) fs - 294; // the mp3 decoder gets unstable at the very end of the song, so subtract a bit to stay on the safe side
									Cur_LBA += Tracks[i].Length;
								}
	/*							else
								{
									// WAV File
									Tracks[i].Type = TYPE_WAV;
									Tracks[i].Length = 1000; // probably needs fixing if WAV is really supported...
									Cur_LBA += Tracks[i].Length;
								}*/
							}
							else
							{
								char errmsg [1280];
								Tracks[i].Type = TYPE_ISO;
								Tracks[i].Length = 0;
								Tracks[i].F = NULL;
								if(g_cuefile_TOC_filetype[i] == TYPE_WAV)
									sprintf(errmsg, "Couldn't use audio file \"%s\" for track %02d (missing, or not a 16-bit stereo 44.1 kHz PCM WAV file).", g_cuefile_TOC_filenames[i], SCD.TOC.Tracks[i].Num);
								else if(wav_offset < 0)
									sprintf(errmsg, "Couldn't use audio file \"%s\" for track %02d: not a valid %s file.", g_cuefile_TOC_filenames[i], SCD.TOC.Tracks[i].Num, g_cuefile_TOC_filetype[i] == TYPE_OGG ? "Ogg Vorbis" : "FLAC");
								else
									sprintf(errmsg, "Couldn't find audio file \"%s\" for track %02d.", g_cuefile_TOC_filenames[i], SCD.TOC.Tracks[i].Num);
								Core_Message("Cue File Warning", errmsg);
							}
						}
						break;
					}
				}
			}
			num_track = g_cuefile_TOC.Last_Track+1;
			if(num_track < 2) num_track = 2;
		}
		else if(CD_Load_System == FILE_ISO) // old code, when there's no CUE file to figure out where to get the audio tracks from
		{
			// this checks for MP3s in a bunch of different possible places and registers tracks for them

			int isoNamelen = strlen(iso_name);

			Cur_LBA = Tracks[0].Length;				// Size in sectors

			for(num_track = 2, i = 0; i < 100; i++)
			{
				int jj;
				for(jj = 0; jj < 80; jj++)
				{
					int j = jj % 40;
					strcpy(tmp_name, iso_name);
					if(jj < 40)
					{
						if(isoNamelen <= 4) break;
						tmp_name[isoNamelen - 4] = 0;
					}
					else
					{
						if(isoNamelen <= 6) break;
						tmp_name[isoNamelen - 6] = 0;
					}
					sprintf(tmp_ext, exts[j], i);
					strcat(tmp_name, tmp_ext);

					tmp_file = fopen(tmp_name, "rb");
	  
					if (tmp_file)
					{
						float fs;

						fs = (float) Core_File_Size(tmp_name);				// used to calculate length

						Tracks[num_track - SCD.TOC.First_Track].F = tmp_file; 

						strncpy(Tracks[num_track - SCD.TOC.First_Track].filename, tmp_name, 512);
						Tracks[num_track - SCD.TOC.First_Track].filename[511] = 0;
						
						SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].Num = num_track;
						SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].Type = 0;			// AUDIO

						if (j >= 10)
							Cur_LBA += 150;	// gens64: WAV: the 2 s pause before each track, as Genesis Plus GX

						LBA_to_MSF(Cur_LBA, &(SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].MSF));

		#ifdef DEBUG_CD
						fprintf(debug_SCD_file, "Track %i - %02d:%02d:%02d ", num_track - SCD.TOC.First_Track, SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].MSF.M, SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].MSF.S, SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].MSF.F);
						if (SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].Type) fprintf(debug_SCD_file, "DATA\n");
						else fprintf(debug_SCD_file, "AUDIO\n");
		#endif
				
						if (j < 10)
						{
							// MP3 File
							Tracks[num_track - SCD.TOC.First_Track].Type = TYPE_MP3;
							fs /= (float) (MP3_Get_Bitrate(Tracks[num_track - 1].F) >> 3);
							fs *= 75;
							Tracks[num_track - SCD.TOC.First_Track].Length = (int) fs;
							Cur_LBA += Tracks[num_track - SCD.TOC.First_Track].Length;
						}
						else if (j >= 20)
						{
							// gens64: Ogg Vorbis or FLAC file, exact length (unusable: silence of 1000 sectors as WAV)
							int type = j < 30 ? TYPE_OGG : TYPE_FLAC, len = CDDA_Length(tmp_file, type);
							Tracks[num_track - SCD.TOC.First_Track].Type = type;
							Tracks[num_track - SCD.TOC.First_Track].Wav_Offset = 0;
							Tracks[num_track - SCD.TOC.First_Track].Length = len ? len : 1000;
							if(!len)
							{
								fclose(tmp_file);
								Tracks[num_track - SCD.TOC.First_Track].F = NULL;
							}
							Cur_LBA += Tracks[num_track - SCD.TOC.First_Track].Length;
						}
						else
						{
							// WAV File (gens64: exact length; unusable WAV: silence of 1000 sectors as r341)
							int wav_offset = 0, wav_len = Wav_Open(tmp_file, &wav_offset);
							if (wav_len > 150)
							{
								/* as GPGX: silence at sector 100 of the file = the 2 s pause is in the file */
								unsigned char z[4] = {1, 1, 1, 1};
								fseek(tmp_file, wav_offset + 100 * 2352, SEEK_SET);
								fread(z, 1, 4, tmp_file);
								if (!(z[0] | z[1] | z[2] | z[3]))
								{
									wav_offset += 150 * 2352;
									wav_len -= 150;
								}
							}
							Tracks[num_track - SCD.TOC.First_Track].Type = TYPE_WAV;
							Tracks[num_track - SCD.TOC.First_Track].Wav_Offset = wav_offset;
							Tracks[num_track - SCD.TOC.First_Track].Length = wav_len ? wav_len : 1000;
							if(!wav_len)
							{
								fclose(tmp_file);
								Tracks[num_track - SCD.TOC.First_Track].F = NULL;
							}
							Cur_LBA += Tracks[num_track - SCD.TOC.First_Track].Length;
						}

						jj = 1000;
						num_track++;
					}
				}
			}

			/*
			//	Faking some audios tracks if no present

				if (num_track == 2)
				{
					for(; num_track < 95; num_track++)
					{
						SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].Num = num_track;
						SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].Type = 0;			// AUDIO

						LBA_to_MSF(Cur_LBA, &(SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].MSF));

						Cur_LBA += 100;
					}
				}
			*/	

			SCD.TOC.Last_Track = num_track - 1;

		}
				

		SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].Num = num_track;
		SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].Type = 0;

		// Modif N.
		{
			_scd_track* track;
			if(!(Tracks[num_track - SCD.TOC.First_Track - 1].Type == TYPE_ISO || Tracks[num_track - SCD.TOC.First_Track - 1].Type == TYPE_BIN))
			{ // if the last track was an MP3 track, move the max position after it, otherwise we'll use the ISO filesize + the current LBA deficit
				int Prev_LBA = MSF_to_LBA(&SCD.TOC.Tracks[num_track - SCD.TOC.First_Track - 1].MSF);
				int Expected_LBA = Prev_LBA + Tracks[num_track - SCD.TOC.First_Track - 1].Length;
				LBA_Deficit += Expected_LBA - Max_LBA;
			}
			track = &SCD.TOC.Tracks[num_track - SCD.TOC.First_Track];
			LBA_to_MSF(Max_LBA, &track->MSF);
			AddToMSF(&track->MSF, LBA_Deficit, 0,2,0);
			// gens64 (25.12): the last track of a .cue only (an .iso with MP3 tracks wrote Tracks[-1], before the array)
			if(CD_Load_System == FILE_CUE && g_cuefile_TOC.Last_Track - SCD.TOC.First_Track >= 0 && g_cuefile_TOC.Last_Track - SCD.TOC.First_Track < 100)
				Tracks[g_cuefile_TOC.Last_Track - SCD.TOC.First_Track].Length = Max_LBA - Cur_LBA;
		}

	#ifdef DEBUG_CD
		fprintf(debug_SCD_file, "End CD - %02d:%02d:%02d\n\n", SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].MSF.M, SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].MSF.S, SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].MSF.F);
	#endif
	 
		// Modif N. -- warn if the audio track is too long for the Sega CD to be able to address all of it, or fix it if possible to do so safely
		{
			_msf ninetyNine = {99,59,74};
			int ninetyNineLBA, i, firstMP3, maxLBA;
			ninetyNineLBA = MSF_to_LBA(&ninetyNine);
			maxLBA = MSF_to_LBA(&SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].MSF);
			if(maxLBA > ninetyNineLBA)
			{
				for(i = 0; i < 100; i++)
					if(Tracks[i].Type == TYPE_MP3 || Tracks[i].Type == TYPE_WAV || Tracks[i].Type == TYPE_OGG || Tracks[i].Type == TYPE_FLAC)
						break;
				firstMP3 = i;

				if(firstMP3 == 1)
				{
					// TODO: figure out how to calculate the size of the data section
					// when we don't know where the first audio track starts.
					// since I don't know how, I won't risk guessing how far back we can move the first audio track
				}
				else if(firstMP3 > 1 && firstMP3 < 100)
				{
					int lbadiff = maxLBA - ninetyNineLBA;
					int lba2 = MSF_to_LBA(&SCD.TOC.Tracks[firstMP3].MSF);
					int lba1 = MSF_to_LBA(&SCD.TOC.Tracks[firstMP3-1].MSF);
					int baselbadiff = lba2 - lba1;
					_msf twoMinutes = {2,0,0}; // only has to be nonzero, but I'll be courteous and give it 2 extra minutes
					int twoMinutesLBA = MSF_to_LBA(&twoMinutes);
					int correctionAmount;
					if(lbadiff > baselbadiff - twoMinutesLBA)
						correctionAmount = baselbadiff - twoMinutesLBA; // too much to safely correct for all of it
					else
						correctionAmount = lbadiff;
					// move all the tracks back starting at the first MP3
					for(i = firstMP3; i < num_track; i++)
						AddToMSF(&SCD.TOC.Tracks[i].MSF, -correctionAmount, 0,0,0);
				}

				// warn if it's still too much
				maxLBA = MSF_to_LBA(&SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].MSF);
				if(maxLBA > ninetyNineLBA)
				{
					char errmsg [1024];
					_msf* lastMSF = &SCD.TOC.Tracks[num_track - SCD.TOC.First_Track].MSF;
					sprintf(errmsg, "Warning: The CD size including audio is %02d:%02d:%02d, which is longer than the maximum of %02d:%02d:%02d. You may encounter problems with audio tracks not playing correctly.", lastMSF->M, lastMSF->S, lastMSF->F, ninetyNine.M, ninetyNine.S, ninetyNine.F);
					Core_Message("CD Loading Warning", errmsg);
				}
			}
		}
	}

	return 0;
}


void Unload_ISO(void)
{
	int i;

	CHD_Close();	// gens64

	Track_Played = 99;

	for(i = 0; i < 100; i++)
		played_tracks_linear[i] = 0;

	if(!g_dontResetAudioCache)
	{
		CDDA_Close_All();	// gens64
		for(i = 0; i < 100; i++)
		{
			if (Tracks[i].F) fclose(Tracks[i].F);
			Tracks[i].F = NULL;
			Tracks[i].Length = 0;
			Tracks[i].Type = 0;
			Tracks[i].filename[0] = 0;
		}
	}
}

void Get_CUE_ISO_Filename(char *fnamebuf, int fnamebuf_size, char *cue_name)
{
	FILE* cueFile = fopen(cue_name, "r");
	if (cueFile)
	{
		char line [1024], orig_line [1024], temp [1024], filename [1024];
		char* ptr,* tempPtr;
		filename[0] = 0;
		for(;;)
		{
			fgets(line, 1024, cueFile);
			if(feof(cueFile) || ferror(cueFile))
				break;
			strcpy(orig_line, line);	// gens64: the file names as written (case-sensitive file systems)
			_strupr(line);

			// ignore comment lines
			if(!strncmp(line, "REM", 3) || line[0] == '#' || !strncmp(line, "//", 2))
				continue;

			// parse filename from the current line string
			temp[0] = 0;
			tempPtr = temp;
			ptr = line;
			while(*ptr && (*ptr == ' ' || *ptr == '\t')) ptr++;
			if(!strncmp(ptr, "FILE", 4))
			{
				int inQuotes = 0;
				char afterFile = ptr[4];
				ptr += 4;
				while(*ptr && (*ptr == ' ' || *ptr == '\t')) ptr++;
				if(afterFile == ' ' || afterFile == '\t' || afterFile == '\"')
				while(*ptr && *ptr != '\n' && *ptr != '\r')
				{
					if((*ptr == ' ' || *ptr == '\t') && !inQuotes)
						break;

					*tempPtr++ = orig_line[ptr - line];	// gens64: as written

					if(*ptr == '\"')
						if(inQuotes)
							break;
						else
							inQuotes = 1;

					ptr++;
				}
				*tempPtr = 0;
			}

			if(temp[0]) // if a filename was found
			{
				if(strstr(line, "BINARY") || strstr(line, "ISO"))
				{
					char* ptr;
					for(ptr=temp;*ptr;ptr++)
						if(*ptr == '\"')
							*ptr = 0;
					ptr=temp; if(!*ptr) ptr++;
					strcpy(filename, ptr);
					break;
				}
			}
		}

		fclose(cueFile);

		//fnamebuf[0] = 0;
		//if(fnamebuf_size) fnamebuf[fnamebuf_size-1] = 0;
		//strncpy(fnamebuf, filename, fnamebuf_size);

		MakeFilename(fnamebuf, fnamebuf_size, cue_name, filename);
		{
			FILE* isoFile = NULL;
			if(!(strlen(fnamebuf) > 3 && !_stricmp("CUE", &fnamebuf[strlen(fnamebuf) - 3])))
				isoFile = fopen(fnamebuf, "rb");
			if(isoFile)
			{
				fclose(isoFile);
			}
			else
			{
				char* dot;
				strncpy(fnamebuf, cue_name, fnamebuf_size);
				fnamebuf[fnamebuf_size-1] = 0;
				dot = strrchr(fnamebuf, '.');
				if(dot) *dot = 0;
				strncat(fnamebuf, ".iso", fnamebuf_size - strlen(fnamebuf) - 1);
				isoFile = fopen(fnamebuf, "rb");
				if(isoFile)
				{
					fclose(isoFile);
				}
				else
				{
					MakeFilename(fnamebuf, fnamebuf_size, cue_name, filename);
				}
			}
		}
	}
}


// Modif N. -- added Load_CUE function
// This is mainly to support loading CUE files that point to audio data on the CD,
// but they can also point to specific MP3 files on disk.

// Example of a CUE file:
/*
REM lines beginning with REM are comments
REM the following line says what file the game data is in
FILE "Some Sega CD Game.iso" BINARY
REM the first track has the non-audio data
  TRACK 01 MODE1/2352
    INDEX 01 00:00:00
REM all other tracks should be AUDIO
  TRACK 02 AUDIO
REM the INDEX 01 says when the song starts (mm:ss:ff), and the INDEX 01 of the next BINARY track determines when it ends
    INDEX 01 10:00:00
  TRACK 03 AUDIO
    INDEX 01 12:00:00
REM this switches to an MP3 song for track 04
REM caveat: the track before it will get longer, unless maybe you put the MP3 in a new track at the end of the CUE file and swap the track numbers
FILE "My_custom_song.mp3" MP3
  TRACK 04 AUDIO
    INDEX 01 00:00:00
REM switch back to CD audio for the rest of the tracks
FILE "Some Sega CD Game.iso" BINARY
  TRACK 05 AUDIO
    INDEX 01 16:00:00
  TRACK 06 AUDIO
    INDEX 01 18:00:00
  TRACK 07 AUDIO
    INDEX 01 20:59:74
  TRACK 08 AUDIO
    INDEX 01 23:00:00
*/

/* gens64: a .cue with audio tracks only (MP3, WAV, Ogg Vorbis, FLAC files; the music of a cartridge in mode 1,
   as Genesis Plus GX): track 1 at the start of the disc, each file one track, after its PREGAP. No data:
   the data sectors are read as zeros. */
static int Load_Audio_CUE(char *buf, int n)
{
	int i, lba = 0;

	Unload_ISO();
	memset(buf, 0, 0x200);
	if (g_dontResetAudioCache && Tracks[0].F)	// a movie open with the disc: the tracks kept
		return 0;

	SCD.TOC.First_Track = g_cuefile_TOC.First_Track;
	SCD.TOC.Last_Track = g_cuefile_TOC.First_Track + n - 1;
	for (i = 0; i < n; i++)
	{
		int type = g_cuefile_TOC_filetype[i], len = 0, offset = 0;
		FILE *f = fopen(g_cuefile_TOC_filenames[i], "rb");

		if (f)
		{
			if (type == TYPE_WAV)
				len = Wav_Open(f, &offset);
			else if (type == TYPE_MP3)
			{
				int br = MP3_Get_Bitrate(f) >> 3;
				len = br > 0 ? (int)((float) Core_File_Size(g_cuefile_TOC_filenames[i]) / br * 75) - 294 : 0;
			}
			else
				len = CDDA_Length(f, type);
			if (len <= 0)
			{
				char errmsg [1280];
				sprintf(errmsg, "Couldn't use audio file \"%s\" for track %02d (not a supported audio file).", g_cuefile_TOC_filenames[i], i + SCD.TOC.First_Track);
				Core_Message("Cue File Warning", errmsg);
				fclose(f);
				f = NULL;
				len = 0;
			}
		}
		else
		{
			char errmsg [1280];
			sprintf(errmsg, "Couldn't find audio file \"%s\" for track %02d.", g_cuefile_TOC_filenames[i], i + SCD.TOC.First_Track);
			Core_Message("Cue File Warning", errmsg);
		}
		if (g_cuefile_TOC_pregap[i] > 0)
			lba += g_cuefile_TOC_pregap[i];

		SCD.TOC.Tracks[i].Num = i + SCD.TOC.First_Track;
		SCD.TOC.Tracks[i].Type = 0;	// AUDIO
		LBA_to_MSF(lba, &SCD.TOC.Tracks[i].MSF);
		Tracks[i].F = f;
		Tracks[i].Type = f ? type : TYPE_WAV;	// a missing file: silence
		Tracks[i].Length = len;
		Tracks[i].Wav_Offset = offset;
		strncpy(Tracks[i].filename, g_cuefile_TOC_filenames[i], 511);
		Tracks[i].filename[511] = 0;
		lba += len;
	}
	SCD.TOC.Tracks[n].Num = n + SCD.TOC.First_Track;	// lead-out, 2 s after the last track (as Load_CHD)
	SCD.TOC.Tracks[n].Type = 0;
	LBA_to_MSF(lba, &SCD.TOC.Tracks[n].MSF);
	AddToMSF(&SCD.TOC.Tracks[n].MSF, 0, 0, 2, 0);
	return 0;
}

int Load_CUE(char *buf, char *cue_name)
{
	FILE* cueFile = fopen(cue_name, "r");
	char line [1024], orig_line [1024], temp [1024], filename [1024];
	char* ptr,* tempPtr,* typePtr = line;
	int trackIndex = -1, filetype = TYPE_ISO;

	memset(&g_cuefile_TOC, 0, sizeof(g_cuefile_TOC));
	memset(g_cuefile_TOC_pregap, 0xFF, sizeof(g_cuefile_TOC_pregap));	// gens64: -1 = no PREGAP
	memset(g_cuefile_loop, 0, sizeof(g_cuefile_loop));
	memset(g_cuefile_loop_offset, 0, sizeof(g_cuefile_loop_offset));
	g_cuefile_megasd = 0;
	filename[0] = 0;
	g_cuefile_TOC.First_Track = 255;
	g_cuefile_TOC.Last_Track = 0;

	for(;;)
	{
		fgets(line, 1024, cueFile);
		if(feof(cueFile) || ferror(cueFile))
			break;
		strcpy(orig_line, line);	// gens64: the file names as written (case-sensitive file systems)
		_strupr(line);

		// gens64 (25.12): the MegaSD's loop commands of the track (as Genesis Plus GX)
		{
			char *p = line;
			int n = 0;
			while(*p == ' ' || *p == '\t') p++;
			if(!strncmp(p, "REM LOOP", 8) && trackIndex >= 0)
			{
				g_cuefile_loop[trackIndex] = 1;
				g_cuefile_loop_offset[trackIndex] = sscanf(p + 8, "%d", &n) == 1 && n > 0 ? n : 0;
				g_cuefile_megasd = 1;
				continue;
			}
			if(!strncmp(p, "REM NOLOOP", 10) && trackIndex >= 0)
			{
				g_cuefile_loop[trackIndex] = -1;
				g_cuefile_megasd = 1;
				continue;
			}
		}

		// ignore comment lines
		if(!strncmp(line, "REM", 3) || line[0] == '#' || !strncmp(line, "//", 2))
			continue;

		// parse filename from the current line string
		temp[0] = 0;
		tempPtr = temp;
		ptr = line;
		while(*ptr && (*ptr == ' ' || *ptr == '\t')) ptr++;
		if(!strncmp(ptr, "FILE", 4))
		{
			int inQuotes = 0;
			char afterFile = ptr[4];
			ptr += 4;
			while(*ptr && (*ptr == ' ' || *ptr == '\t')) ptr++;
			if(afterFile == ' ' || afterFile == '\t' || afterFile == '\"')
			while(*ptr && *ptr != '\n' && *ptr != '\r')
			{
				if((*ptr == ' ' || *ptr == '\t') && !inQuotes)
					break;

				*tempPtr++ = orig_line[ptr - line];	// gens64: as written

				if(*ptr == '\"')
					if(inQuotes)
						break;
					else
						inQuotes = 1;

				ptr++;
			}
			*tempPtr = 0;
			typePtr = *ptr ? ptr + 1 : ptr;	// gens64: the type after the file name
		}

		if(temp[0]) // if a filename was found
		{
			char* ptr;
			const char* ext;
			for(ptr=temp;*ptr;ptr++)
				if(*ptr == '\"')
					*ptr = 0;
			ptr=temp; if(!*ptr) ptr++;
			strcpy(filename, ptr);
			ext = strrchr(filename, '.');
			if(!ext) ext = "";
			// gens64: the type of the file after its name; an Ogg Vorbis or FLAC file by its extension
			// (written "WAVE", "OGG", "FLAC", "BINARY"...), an MP3 or WAV file for "WAVE" by it, as Genesis Plus GX
			if(!_stricmp(ext, ".ogg"))
				filetype = TYPE_OGG;
			else if(!_stricmp(ext, ".flac"))
				filetype = TYPE_FLAC;
			else if(strstr(typePtr, "BINARY") || strstr(typePtr, "ISO") || strstr(typePtr, "MOTOROLA"))
				filetype = TYPE_ISO;
			else if(strstr(typePtr, "MP3") || !_stricmp(ext, ".mp3"))
				filetype = TYPE_MP3;
			else if(strstr(typePtr, "WAV"))
				filetype = TYPE_WAV;
			else
				filetype = TYPE_ISO;
			continue;
		}

		{
			int trackNum = -1;
			if(1 == sscanf(line, " TRACK %d", &trackNum) && trackIndex < 99)
			{
				_scd_track* track = &g_cuefile_TOC.Tracks[++trackIndex];
				track->Num = trackNum;
				track->Type = strstr(line, "AUDIO") ? 0 : 1;
				if(g_cuefile_TOC.First_Track > trackNum) g_cuefile_TOC.First_Track = trackNum;
				if(g_cuefile_TOC.Last_Track < trackNum) g_cuefile_TOC.Last_Track = trackNum;
				MakeFilename(g_cuefile_TOC_filenames[trackIndex], 1024, cue_name, filename);
				g_cuefile_TOC_filetype[trackIndex] = filetype;
				continue;
			}
		}

		{
			int m,s,f;	// gens64: PREGAP mm:ss:ff (used for WAV tracks)
			if(3 == sscanf(line, " PREGAP %d:%d:%d", &m,&s,&f) && trackIndex >= 0)
			{
				g_cuefile_TOC_pregap[trackIndex] = (m * 60 + s) * 75 + f;
				continue;
			}
		}

		{
			int m,s,f;
			if(3 == sscanf(line, " INDEX 01 %d:%d:%d", &m,&s,&f) && trackIndex >= 0)
			{
				_scd_track* track = &g_cuefile_TOC.Tracks[trackIndex];
				track->MSF.M = m;
				track->MSF.S = s;
				track->MSF.F = f;
				AddToMSF(&track->MSF, 0, 0, (track->Type ? 2 : 4), 0); // not sure why I have to do this
				continue;
			}
		}
	}

	fclose(cueFile);

	if(g_cuefile_TOC.First_Track > g_cuefile_TOC.Last_Track)
		g_cuefile_TOC.First_Track = g_cuefile_TOC.Last_Track;

	// gens64: tracks numbered from TRACK 00 (the Mode 1 hacks): from 1, as Genesis Plus GX (it numbers the
	// tracks in their order)
	if(trackIndex >= 0 && g_cuefile_TOC.First_Track == 0)
	{
		int i;
		for(i = 0; i <= trackIndex; i++)
			g_cuefile_TOC.Tracks[i].Num++;
		g_cuefile_TOC.First_Track++;
		g_cuefile_TOC.Last_Track++;
	}

	// gens64: no data file (BINARY): a .cue with audio tracks only (the music of a cartridge in mode 1)
	{
		int i, data = 0;
		for(i = 0; i <= trackIndex; i++)
			if(g_cuefile_TOC_filetype[i] == TYPE_ISO || g_cuefile_TOC_filetype[i] == TYPE_BIN)
				data = 1;
		if(trackIndex >= 0 && !data)
			return Load_Audio_CUE(buf, trackIndex + 1);
	}

	Get_CUE_ISO_Filename(filename, 1024, cue_name);

	if(filename)
	{
		int retval;

		retval = Load_ISO(buf, filename);
		if(retval == -1)
		{
			MakeFilename(filename, 1024, cue_name, filename);
		}
		return retval;
	}

	return -1;
}

/* gens64: CHD image: TOC from its metadata (cd_chd.c) */
int Load_CHD(char *buf, char *chd_name)
{
	int i, n;
	Unload_ISO();
	if (CHD_Open(chd_name))
		return -1;
	memset(buf, 0, 0x200);
	CHD_Header((unsigned char *)buf, 0x200);
	n = CHD_Tracks();
	SCD.TOC.First_Track = 1;
	SCD.TOC.Last_Track = n;
	for (i = 0; i < n; i++)
	{
		SCD.TOC.Tracks[i].Num = i + 1;
		SCD.TOC.Tracks[i].Type = CHD_Track_Audio(i) ? 0 : 1;
		LBA_to_MSF(CHD_Track_Start(i), &SCD.TOC.Tracks[i].MSF);
		Tracks[i].Type = TYPE_CHD;
		Tracks[i].F = NULL;
		Tracks[i].Length = CHD_Track_End(i) - CHD_Track_Start(i);
		strncpy(Tracks[i].filename, chd_name, 511);
		Tracks[i].filename[511] = 0;
	}
	SCD.TOC.Tracks[n].Num = n + 1;	/* lead-out */
	SCD.TOC.Tracks[n].Type = 0;
	LBA_to_MSF(CHD_TOC_End(), &SCD.TOC.Tracks[n].MSF);
	AddToMSF(&SCD.TOC.Tracks[n].MSF, 0, 0, 2, 0);	/* lead-out 2 s after the last track, as Load_ISO/Load_CUE (movies of the ISO or CUE sync) */
	return 0;
}

int FILE_Read_One_LBA_CDC(void)
{
	int where_read;
	
	//struct cdcstruct cdc = CDC; // enable this for stupid debuggers that don't realize CDC is a variable

	if ((CDD.Control & 0x0100) && CHD_On)	// gens64: DATA from a CHD image
	{
		CHD_Read_Data(SCD.Cur_LBA, (unsigned char *)cp_buf);
	}
	else if (CDD.Control & 0x0100)					// DATA
	{
		if (Tracks[0].F == NULL) return -1;
		if (Tracks[0].Type != TYPE_ISO && Tracks[0].Type != TYPE_BIN)	// gens64: a .cue with audio tracks only
		{
			memset(cp_buf, 0, 2048);
			goto data_read;
		}

		if (SCD.Cur_LBA < 0) where_read = 0;
		else if (SCD.Cur_LBA >= Tracks[0].Length) where_read = Tracks[0].Length - 1;
		else where_read = SCD.Cur_LBA;

		if (Tracks[0].Type == TYPE_ISO) where_read <<= 11;
		else where_read = (where_read * 2352 + 16);

		// TODO: this memset needs to happen instead of the fread when playing track 01 from the BIOS
		//       but I don't know what the condition is supposed to be (maybe !(CDC.CTRL.B.B1 & 0x20))
		//memset(cp_buf, 0, 2048);

		fseek(Tracks[0].F, where_read, SEEK_SET);
		fread(cp_buf, 1, 2048, Tracks[0].F);
data_read:;

#ifdef DEBUG_CD
		fprintf(debug_SCD_file, "\n\nRead file CDC 1 data sector :\n");
#endif
	}
	else										// AUDIO
	{
		int index;
		index = SCD.Cur_Track - SCD.TOC.First_Track;
		
		if (Tracks[index].Type == TYPE_MP3 || Tracks[index].Type == TYPE_OGG || Tracks[index].Type == TYPE_FLAC)
		{
			// gens64: MP3, Ogg Vorbis or FLAC file, decoded as it plays (cdda_dec.c)
			CDDA_Play_Sector(index, SCD.Cur_LBA - Track_to_LBA(SCD.Cur_Track));
		}
		else if(Tracks[index].Type == TYPE_CHD) // gens64: CHD audio track
		{
			CHD_Read_Audio(index, SCD.Cur_LBA, (unsigned char *)cp_buf);
#ifdef WAV_TRACE
			{ static FILE *wt; if (!wt) wt = fopen("chd_trace.txt", "w"); if (wt) { int k, nz = 0; for (k = 0; k < 2352; k++) nz |= cp_buf[k]; fprintf(wt, "%d %d %d\n", SCD.Cur_Track, SCD.Cur_LBA, nz != 0); fflush(wt); } }
#endif
			Write_CD_Audio((short *) cp_buf, 44100, 2, 588);
		}
		else if(Tracks[index].Type == TYPE_WAV) // gens64: WAV track, read like BINARY audio
		{
			int pos = SCD.Cur_LBA - Track_to_LBA(SCD.Cur_Track);
			memset(cp_buf, 0, 2352);
			if(Tracks[index].F && pos >= 0 && pos < Tracks[index].Length)
			{
				fseek(Tracks[index].F, Tracks[index].Wav_Offset + pos * 2352, SEEK_SET);
				fread(cp_buf, 1, 2352, Tracks[index].F);
#ifdef WAV_TRACE
				{ static FILE *wt; if (!wt) wt = fopen("wav_trace.txt", "w"); if (wt) { int k, nz = 0; for (k = 0; k < 2352; k++) nz |= cp_buf[k]; fprintf(wt, "%d %d %d %d\n", SCD.Cur_Track, pos, SCD.Cur_LBA, nz != 0); fflush(wt); } }
#endif
			}
			Write_CD_Audio((short *) cp_buf, 44100, 2, 588);
		}
		else if(Tracks[index].Type == TYPE_ISO) // Modif N. -- added case to allow using music from the ISO file (cue file support)
		{
			if(Tracks[index].F)
			{
				// convert virtual LBA (Cur_LBA) to an actual read offset
				int curTrack = LBA_to_Track(SCD.Cur_LBA);
				int lbaOffset = SCD.Cur_LBA - Track_to_LBA(curTrack);
				int lbaBase = SCD.Cur_LBA; 
				int lba, where_read, i;
				for(i = 0; i < 100; i++)
				{
					int j = i ? i : curTrack-1; // first we check where it normally is, so that we usually leave this loop on the first iteration... if that fails, then loop through the other possible tracks
					if(g_cuefile_TOC.Tracks[j].Num == curTrack)
					{
						lbaBase = MSF_to_LBA(&g_cuefile_TOC.Tracks[j].MSF);
						break;
					}
				}
				lba = lbaBase + lbaOffset;
				where_read = (lba - 150) * 588*4 + 16;
				if(where_read < 0) where_read = 0;

				// copy audio data to buffer
				fseek(Tracks[index].F, where_read, SEEK_SET);
				fread(cp_buf, 1, 588*4, Tracks[index].F);
				Write_CD_Audio((short *) cp_buf, 44100, 2, 588);
			}
		}

#ifdef DEBUG_CD
		fprintf(debug_SCD_file, "\n\nRead file CDC 1 audio sector :\n");
#endif
	}

	// Update CDC stuff

	CDC_Update_Header();

	if (CDD.Control & 0x0100)			// DATA track
	{
		if (CDC.CTRL.B.B0 & 0x80)		// DECEN = decoding enable
		{
			if (CDC.CTRL.B.B0 & 0x04)	// WRRQ : this bit enable write to buffer
			{
				// CAUTION : lookahead bit not implemented

				SCD.Cur_LBA++;

				CDC.WA.N = (CDC.WA.N + 2352) & 0x7FFF;		// add one sector to WA
				CDC.PT.N = (CDC.PT.N + 2352) & 0x7FFF;

				memcpy(&CDC.Buffer[CDC.PT.N + 4], cp_buf, 2048);
				memcpy(&CDC.Buffer[CDC.PT.N], &CDC.HEAD, 4);

#ifdef DEBUG_CD
				fprintf(debug_SCD_file, "\nRead -> WA = %d  Buffer[%d] =\n", CDC.WA.N, CDC.PT.N & 0x3FFF);
				fprintf(debug_SCD_file, "Header 1 = %.2X %.2X %.2X %.2X\n", CDC.HEAD.B.B0, CDC.HEAD.B.B1, CDC.HEAD.B.B2, CDC.HEAD.B.B3);
//				fwrite(Buf_Read, 1, 2048, debug_SCD_file);
//				fprintf(debug_SCD_file, "\nCDC buffer =\n");
//				fwrite(&CDC.Buffer[CDC.PT.N], 1, 2052, debug_SCD_file);
				fprintf(debug_SCD_file, "Header 2 = %.2X %.2X %.2X %.2X --- %.2X %.2X\n\n", CDC.Buffer[(CDC.PT.N + 0) & 0x3FFF], CDC.Buffer[(CDC.PT.N + 1) & 0x3FFF], CDC.Buffer[(CDC.PT.N + 2) & 0x3FFF], CDC.Buffer[(CDC.PT.N + 3) & 0x3FFF], CDC.Buffer[(CDC.PT.N + 4) & 0x3FFF], CDC.Buffer[(CDC.PT.N + 5) & 0x3FFF]);
#endif
			}

			CDC.STAT.B.B0 = 0x80;

			if (CDC.CTRL.B.B0 & 0x10)		// determine form bit form sub header ?
			{
				CDC.STAT.B.B2 = CDC.CTRL.B.B1 & 0x08;
			}
			else
			{
				CDC.STAT.B.B2 = CDC.CTRL.B.B1 & 0x0C;
			}

			if (CDC.CTRL.B.B0 & 0x02)
				CDC.STAT.B.B3 = 0x20;	// ECC done
			else
				CDC.STAT.B.B3 = 0x00;	// ECC not done

			if (CDC.IFCTRL & 0x20)
			{
				if (Int_Mask_S68K & 0x20) sub68k_interrupt(5, -1);

#ifdef DEBUG_CD
				fprintf(debug_SCD_file, "CDC - DEC interrupt\n");
#endif

				CDC.IFSTAT &= ~0x20;		// DEC interrupt happen
				CDC_Decode_Reg_Read = 0;	// Reset read after DEC int
			}
		}
	}
	else				// AUDIO track
	{
		SCD.Cur_LBA++;		// Always increment sector if audio

		CDC.WA.N = (CDC.WA.N + 2352) & 0x7FFF;		// add one sector to WA
		CDC.PT.N = (CDC.PT.N + 2352) & 0x7FFF;

		if (CDC.CTRL.B.B0 & 0x80)		// DECEN = decoding enable
		{
			if (CDC.CTRL.B.B0 & 0x04)	// WRRQ : this bit enable write to buffer
			{
				// CAUTION : lookahead bit not implemented

				memcpy(&CDC.Buffer[CDC.PT.N], cp_buf, 2352);
			}

			CDC.STAT.B.B0 = 0x80;

			if (CDC.CTRL.B.B0 & 0x10)		// determine form bit form sub header ?
			{
				CDC.STAT.B.B2 = CDC.CTRL.B.B1 & 0x08;
			} 
			else
			{
				CDC.STAT.B.B2 = CDC.CTRL.B.B1 & 0x0C;
			}

			if (CDC.CTRL.B.B0 & 0x02)
				CDC.STAT.B.B3 = 0x20;	// ECC done
			else
				CDC.STAT.B.B3 = 0x00;	// ECC not done

			if (CDC.IFCTRL & 0x20)
			{
				if (Int_Mask_S68K & 0x20) sub68k_interrupt(5, -1);

#ifdef DEBUG_CD
				fprintf(debug_SCD_file, "CDC - DEC interrupt\n");
#endif

				CDC.IFSTAT &= ~0x20;		// DEC interrupt happen
				CDC_Decode_Reg_Read = 0;	// Reset read after DEC int
			}
		}
	}

	return 0;
}


int FILE_Play_CD_LBA(int async)
{
	int Track_LBA_Pos;

#ifdef DEBUG_CD
	fprintf(debug_SCD_file, "Play FILE Comp\n");
#endif

	if (Tracks[SCD.Cur_Track - SCD.TOC.First_Track].F == NULL)
	{
		return 1;
	}

	Track_LBA_Pos = SCD.Cur_LBA - Track_to_LBA(SCD.Cur_Track);
	if (Track_LBA_Pos < 0) Track_LBA_Pos = 0;

	if (Tracks[SCD.Cur_Track - SCD.TOC.First_Track].Type == TYPE_MP3 || Tracks[SCD.Cur_Track - SCD.TOC.First_Track].Type == TYPE_OGG || Tracks[SCD.Cur_Track - SCD.TOC.First_Track].Type == TYPE_FLAC)
	{
		Track_Played = SCD.Cur_Track - SCD.TOC.First_Track;	// gens64: as MP3_Play (in savestates); the sound is decoded as it plays
		return 0;
	}
	else if (Tracks[SCD.Cur_Track - SCD.TOC.First_Track].Type == TYPE_WAV)
	{
		return 2;
	}
	else
	{
		return 3;
	}

	return 0;
}

/* gens64 (25.12): the .cue has the MegaSD's commands ("REM LOOP", "REM NOLOOP"): a disc for the MegaSD
   (the Auto choice of Load ROM + CD, as Genesis Plus GX) */
int CUE_Is_MegaSD(const char *cue_name)
{
	FILE *f = fopen(cue_name, "r");
	char line[1024];
	int r = 0;
	if (!f)
		return 0;
	while (!r && fgets(line, sizeof(line), f))
	{
		char *p = line;
		while (*p == ' ' || *p == '\t') p++;
		_strupr(p);
		r = !strncmp(p, "REM LOOP", 8) || !strncmp(p, "REM NOLOOP", 10);
	}
	fclose(f);
	return r;
}

/* gens64 (25.12): sector lba of audio track `index` (from 0) as 16-bit stereo 44.1 kHz, 588 samples, without
   the Sega CD's buffers (the MegaSD: megasd_cd.c); outside the track or unreadable: silence */
void FILE_Get_Audio_Sector(int index, int lba, short *out)
{
	int track, pos;
	memset(out, 0, 2352);
	if (index < 0 || index >= 100 || !Tracks[index].Type)
		return;
	track = index + SCD.TOC.First_Track;
	pos = lba - Track_to_LBA(track);
	switch (Tracks[index].Type)
	{
	case TYPE_MP3:
	case TYPE_OGG:
	case TYPE_FLAC:
		CDDA_Get_Sector(index, pos, out);
		break;
	case TYPE_CHD:
		CHD_Read_Audio(index, lba, (unsigned char *)out);
		break;
	case TYPE_WAV:
		if (Tracks[index].F && pos >= 0 && pos < Tracks[index].Length)
		{
			fseek(Tracks[index].F, Tracks[index].Wav_Offset + pos * 2352, SEEK_SET);
			fread(out, 1, 2352, Tracks[index].F);
		}
		break;
	case TYPE_ISO:
	case TYPE_BIN:
		if (Tracks[index].F)
		{
			// as FILE_Read_One_LBA_CDC: the track's place in the file from the .cue
			int base = lba, i, where;
			for (i = 0; i < 100; i++)
				if (g_cuefile_TOC.Tracks[i].Num == track)
				{
					base = MSF_to_LBA(&g_cuefile_TOC.Tracks[i].MSF);
					break;
				}
			where = (base + pos - 150) * 2352 + 16;
			if (where < 0)
				where = 0;
			fseek(Tracks[index].F, where, SEEK_SET);
			fread(out, 1, 2352, Tracks[index].F);
		}
		break;
	}
}
