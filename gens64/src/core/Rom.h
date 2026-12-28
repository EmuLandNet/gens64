
#ifndef ROM_H
#define ROM_H


#define GENESIS_ROM      2
#define _32X_ROM         4
#define SEGACD_IMAGE     6
#define SEGACD_32X_IMAGE 8
#define COMPRESSED_IMAGE 10


#ifdef __cplusplus
extern "C" {
#endif

struct Rom {
	char Console_Name[17];
	char Copyright[17];
	char Rom_Name[49];
	char Rom_Name_W[49];
	char Type[3];
	char Version[13];
	unsigned int Checksum;
	char IO_Support[17];
	unsigned int Rom_Start_Address;
	unsigned int Rom_End_Address;
	unsigned int R_Size;
	char Ram_Infos[13];
	unsigned int Ram_Start_Address;
	unsigned int Ram_End_Address;
	char Modem_Infos[13];
	char Description[41];
	char Countries[4];
};

extern int File_Type_Index;
extern struct Rom *Game;
#define MAX_RECENT_ROMS 20
extern char Recent_Rom[MAX_RECENT_ROMS][1024];
extern char IPS_Dir[1024];
extern char Rom_Dir[1024];
#include <stddef.h>
extern char Rom_Name[512];
extern char Rom_Name_Old[512];
extern char Rom_Logical_Name[1024];	// gens64: the ROM / image as opened (files beside it)
void Rom_File_Name(char *out, size_t size, const char *dir, const char *ext);
extern char US_CD_Bios[1024];
extern char EU_CD_Bios[1024];
extern char JA_CD_Bios[1024];
extern char _32X_Genesis_Bios[1024];
extern char _32X_Master_Bios[1024];
extern char _32X_Slave_Bios[1024];
extern char Genesis_Bios[1024];

void Get_Name_From_Path(char *Full_Path, char *Name);
void Get_Dir_From_Path(char *Full_Path, char *Dir);
void Update_CD_Rom_Name(char *Name);
void Set_CD_Image_Name(const char *name);	// gens64: the Sega CD files named by the image (NULL: no disc)
extern char CD_Title[64];	// gens64: the title in the header of the disc
int Detect_Format(char *Name);
int Detect_Format_Raw(char *Name);	/* gens64: by the content only (Load_ISO); Detect_Format: a .cue / .iso / .chd not recognised is a Sega CD disc */
int Get_Rom(void *hWnd);
int Pre_Load_Rom(void *hWnd, const char *Name);
int Open_Rom(const char *Name, int type_index);
int Open_Rom_CD(const char *rom, const char *iso, int x32);	/* gens64: a cartridge with a Sega CD image (mode 1; x32: -1 by the ROM, 0 / 1 the 32X) */
extern int CD_Addon;	/* gens64 (25.12): the add-on of Open_Rom_CD: 0 Auto (a .cue with "REM LOOP": MegaSD), 1 Sega CD, 2 MegaSD */
int Reload_Rom_CD(void);	/* the same again (a movie from the start) */
extern char Mode1_Rom[1024], Mode1_Iso[1024];	/* the files of mode 1 */
int Load_Rom_CC(char *Name, int Size);
struct Rom *Load_Bios(void *hWnd, char *Name);
struct Rom *Load_Rom(void *hWnd, char *Name, int inter);
//struct Rom *Load_Rom_Zipped(HWND hWnd, char *Name, int inter);
unsigned short Calculate_Checksum(void);
void Fix_Checksum(void);
unsigned int Calculate_CRC32(void);
int IPS_Patching();
void Free_Rom(struct Rom *Rom_Name);

#ifdef __cplusplus
};
#endif

#endif