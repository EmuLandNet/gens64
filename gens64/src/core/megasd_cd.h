/* gens64 (25.12): the CD audio of the MegaSD flash cartridge (Terraonion; "MD+" hacks: Streets of Rage,
   Comix Zone, Rocket Knight Adventures MD+), as Genesis Plus GX (cart_hw/megasd.c).

   A Mega Drive game with a disc image beside it (Load ROM + CD: the add-on MegaSD, or Auto with a .cue that
   has the MegaSD's "REM LOOP" / "REM NOLOOP"). The game writes 0xCD54 to 03F7FA: the overlay at
   03F7F6-03FFFF answers (ID "BATE", result port 03F7FC, command port 03F7FE, a 2 KB buffer at 03F800);
   commands play the disc's audio tracks (once, in a loop, from a sector), pause with a fade, resume, set
   the volume, report whether a track plays. The tracks are read by cd_file.c (BINARY, WAV, MP3, OGG,
   FLAC, CHD). No Sega CD: the cartridge runs as on a Mega Drive.

   The music advances by the frame (735 samples of 44.1 kHz at 60 Hz, 882 at 50 Hz), not by the sound
   rate: the state (position, track, loop, volume) is the same whatever the sound settings, and goes into
   the savestate (MEGASD_CD_STATE_SIZE, only with the MegaSD). Without a disc nothing changes: writes
   to 03F7FA are ignored as before (the movies of these ROMs keep their sync). */
#ifndef GENS64_MEGASD_CD_H
#define GENS64_MEGASD_CD_H

#ifdef __cplusplus
extern "C" {
#endif

#define MEGASD_CD_STATE_SIZE 0x880

extern int MegaSD_CD_On;	/* a disc for the MegaSD is loaded (Mega Drive only) */

int MegaSD_CD_Open(const char *image);	/* .cue or .chd; 0 if it could not be read */
void MegaSD_CD_Close(void);
void MegaSD_CD_Reset(void);	/* reset (hard or soft): no music, overlay off */
/* the overlay: 1 if the access is the MegaSD's (03F7F6-03FFFF with the overlay on, the word write to 03F7FA) */
int MegaSD_CD_Read(unsigned int a, int word, unsigned int *value);
int MegaSD_CD_Write(unsigned int a, unsigned int d, int word);
/* the frame's music: buf NULL (no sound) advances it all the same */
void MegaSD_CD_Frame(int **buf, int length);
void MegaSD_CD_Save(unsigned char *data);
void MegaSD_CD_Load(const unsigned char *data);

#ifdef __cplusplus
}
#endif

#endif
