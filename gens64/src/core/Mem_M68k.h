#ifndef _MEM_M68K_H
#define _MEM_M68K_H

#ifdef __cplusplus
extern "C" {
#endif

extern unsigned char Ram_68k[64 * 1024];
#define ROM_DATA_MAX (128 * 1024 * 1024)	/* gens64: largest ROM (r341: 6 MB; 128 MB = 256 pages of the Sega mapper, as PicoDrive) */
extern unsigned char Rom_Data[ROM_DATA_MAX];

/* gens64: mapper for ROMs over 6 MB (Mem_M68k_asm.c) */
extern unsigned int Rom_Mapper, Rom_Mask;
extern unsigned int Rom_Page[32];
extern unsigned char Mapper_Bank[8], Mapper_Ctrl;
void Mapper_Init(int system);
void Mapper_Reset(void);
void Mapper_Restore(void);
extern unsigned int X32_Mapper;	/* gens64: 32X ROM with the Sega mapper (Mem_M68k_asm.c) */
extern unsigned int Rom_Data_Used;	/* gens64: bytes of Rom_Data written since the last clear (Rom.cpp) */

/* gens64: 68000 speed (% of the normal clock) and 2 MB RAM, effective values */
#define RAM_EXT_SIZE 0x1F0000	/* E00000-FEFFFF */
extern unsigned int M68K_Speed;
extern unsigned char Ram_68k_2MB;
extern unsigned char Ram_Ext[RAM_EXT_SIZE];
extern unsigned char SRAM[64 * 1024];
extern unsigned char Ram_Backup_Ex[64 * 1024];
extern unsigned char Genesis_Rom[2 * 1024];
extern unsigned char _32X_Genesis_Rom[256];
extern int CD32X_Mode;	/* gens64: Sega CD + 32X (Mem_M68k_asm.c) */
extern int CD32X_RamCart;	/* gens64: ... with the 32X RAM cartridge (25.12) */
extern unsigned char CD32X_Cart68k[0x400000];
void CD32X_Map(void);
extern int SegaCD_Mode1;	/* gens64: Sega CD mode 1: a cartridge with the Sega CD (Mem_M68k_asm.c) */
extern unsigned char Mode1_Bios[0x20000];
int TMSS_Used(void);	/* gens64: the BIOS ran at this power-on */
extern int Gens64_TMSS, Gens64_TMSS_Block;	/* gens64: CPU > TMSS; off in netplay (Mem_M68k_asm.c) */

extern void *_32X_M68K_Read_Byte_Table[0x20];
extern void *_32X_M68K_Read_Word_Table[0x20];
extern void *_32X_M68K_Write_Byte_Table[0x10];
extern void *_32X_M68K_Write_Word_Table[0x10];

extern void *M68K_Read_Byte_Table[0x20];
extern void *M68K_Read_Word_Table[0x20];
extern void *M68K_Write_Byte_Table[0x10];
extern void *M68K_Write_Word_Table[0x10];

extern unsigned int Rom_Size;

extern int SRAM_Start;
extern int SRAM_End;
extern int SRAM_ON;
extern int SRAM_Write;
extern int SRAM_Custom;

extern int BRAM_Ex_State;
extern int BRAM_Ex_Size;

extern int Z80_M68K_Cycle_Tab[512];

extern int S68K_State;
extern int Z80_State;
extern int Last_BUS_REQ_Cnt;
extern int Last_BUS_REQ_St;
extern int Bank_M68K;
extern int Bank_SH2;
extern int Fake_Fetch;

extern int CPL_M68K;
extern int CPL_S68K;
extern int CPL_Z80;
extern int Cycles_M68K;
extern int Cycles_S68K;
extern int Cycles_Z80;

extern int Game_Mode;
extern int CPU_Mode;
extern int Gen_Mode;
extern int Gen_Version;

void Init_Memory_M68K(int System_ID);
/* gens64: M68K_RB / M68K_RW return eax as the read handler left it (Starscream uses all of it);
   the macros give C/C++ callers the byte / word, as the narrow return types of the asm days did */
unsigned int M68K_RB(unsigned int Adr);
unsigned int M68K_RW(unsigned int Adr);
#define M68K_RB(a) ((unsigned char)M68K_RB(a))
#define M68K_RW(a) ((unsigned short)M68K_RW(a))
void M68K_WBC(unsigned int Adr, unsigned int Data);
void M68K_WB(unsigned int Adr, unsigned int Data);
void M68K_WW(unsigned int Adr, unsigned int Data);
void Update_SegaCD_Timer(void);

#ifdef __cplusplus
};
#endif

#endif
