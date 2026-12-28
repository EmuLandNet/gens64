#ifndef SAVE_H_
#define SAVE_H_

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif


#define GENESIS_V9_LENGTH  0x34380
#define GENESIS_V8_LENGTH  0x34353
#define GENESIS_V7_LENGTH  0x3434E
#define GENESIS_V6_LENGTH  0x22C68
#define SEGACD_V9_LENGTH_EX  0xF3D40
#define SEGACD_V8_LENGTH_EX  0xF3D2F
#define G32X_V9_LENGTH_EX  0x849E0
#define G32X_V8_LENGTH_EX  0x849BF

#define LATEST_SAVESTATE_VERSION        9
#define GENESIS_STATE_LENGTH   GENESIS_V9_LENGTH
#define SEGACD_LENGTH_EX        SEGACD_V9_LENGTH_EX
#define G32X_LENGTH_EX            G32X_V9_LENGTH_EX

// gens64: + the 2 MB RAM (1984 KB after the Genesis block, Genesis only)
#define MAX_STATE_FILE_LENGTH (GENESIS_STATE_LENGTH + SEGACD_LENGTH_EX + G32X_LENGTH_EX + 0x1F0000 + 0x47000 + 0x400000 + 0x1000) // gens64: + 2 MB RAM, + Paprium (PAPRIUM_STATE_SIZE), + MegaSD cartridge area (MEGASD_STATE_SIZE)
// gens64: 'S', 68000 speed and 2 MB RAM flag in the alignment padding before H_Counter_Table
#define GENESIS_SETTINGS_OFFSET 0x33EB4

extern char State_Dir[1024];
extern char SRAM_Dir[1024];
extern char BRAM_Dir[1024];
extern unsigned short FrameBuffer[336 * 240];
extern unsigned int FrameBuffer32[336 * 240];

#ifdef _MSC_VER
	#define ALIGN16 __declspec(align(16)) // 16-byte alignment speeds up memcpy for size >= 0x100 (as of VS2005, if SSE2 is supported at runtime)
#else
	#define ALIGN16 __attribute__((aligned(16))) /* gens64: match MSVC */
#endif

extern ALIGN16 unsigned char State_Buffer[MAX_STATE_FILE_LENGTH];

int Change_File_S(char *Dest, char *Dir, char *Titre, char *Filter, char *Ext, void *hwnd);
int Change_File_L(char *Dest, char *Dir, char *Titre, char *Filter, char *Ext, void *hwnd);
int Change_Dir(char *Dest, char *Dir, char *Titre, char *Filter, char *Ext, void *hwnd);
FILE *Get_State_File();
void Get_State_File_Name(char *name);
int Load_State_From_Buffer(unsigned char *buf);
int Save_State_To_Buffer(unsigned char *buf);
int Gens64_State_Length(void);	// gens64 (25.12): the length Save_State_To_Buffer writes now
int Save_State_To_Buffer_(unsigned char *buf);
extern int Gens64_State_Volatile[8][2];	/* gens64: offset, size of the bytes with host addresses */
extern int Gens64_State_Volatile_Count;
extern int Gens64_Desync_Warnings;	/* gens64 (28.12): the movie's desync warnings shown ([Options] Movie Desync Warnings) */
extern int Gens64_State_Pads_Always;	/* gens64: pad types of ports 1, 2 from a state: 1 always, 0 only with a movie */
int Load_State(char *Name);
int Save_State(char *Name);
int Import_Genesis(unsigned char *Data);
void Export_Genesis(unsigned char *Data);
int Import_SegaCD(unsigned char *Data);
void Export_SegaCD(unsigned char *Data);
int Import_32X(unsigned char *Data);
void Export_32X(unsigned char *Data);
int Save_Config(char *File_Name);
int Save_As_Config(void *hWnd);
int Load_Config(char *File_Name, void *Game_Active);
int Load_As_Config(void *hWnd, void *Game_Active);
int Load_SRAM(void);
int Clear_Game_Saves(void);	// gens64 (28.12)
extern int Save_Netplay, Save_Netplay_Next;	// gens64: netplay's own SRAM / BRAM (save.cpp)
int Load_SRAMFromBuf(char *buf);
int Save_SRAM(void);
int Save_SRAMToBuf(char *buf);
int Load_BRAM(void);
int Save_BRAM(void);
int Load_BRAM_File(const char *Name);	// gens64: File > Load BRAM...
int Save_BRAM_File(const char *Name);	// gens64: File > Save BRAM As...
void Format_Backup_Ram(void);

#ifdef __cplusplus
};
#endif

#endif