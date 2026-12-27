#include <stdio.h>
#include "Cpu_68k.h"
#include "mem_M68K.h"
#include "mem_S68K.h"
#include "mem_SH2.h"
#include "save.h"
#include "ym2612.h"
#include "misc.h"
#include "gfx_cd.h"
#include "megasd.h"
#include "megasd_cd.h"

/* gens64: a 32X ROM over 4 MB (Sega mapper, X32_Mapper) shows only its first 4 MB at 000000 (the
   windows); Rom_Size - 1 would also cover 880000/900000, where the 32X shows the cartridge again
   (Alien vs Predator: the 68000 ran its boot code from the wrong place) */
#define ROM_FETCH_END ((X32_Mapper && Rom_Size > 0x400000) ? 0x3FFFFF : Rom_Size - 1)

#include "io.h"
#include "cd_sys.h"
#include "gens64_addr.h"
#include "yx5200.h"
#include "svp.h"
#include "sfteam.h"
#include "paprium.h"


#define GENESIS 0
#define _32X    1
#define SEGACD  2

/*** global variables ***/

struct S68000CONTEXT Context_68K;

extern int TMSS_Active;	/* gens64: TMSS (Mem_M68k_asm.c) */
void TMSS_Power_On(const char *bios, int allowed);
void TMSS_Off(void);
void TMSS_Map(void);
void Mode1_Map(int x32);	/* gens64: Sega CD mode 1 */
void CD32X_Map(void);	/* gens64: Sega CD + 32X */
extern int CD32X_Mode, CD32X_RamCart;
extern unsigned char CD32X_Cart68k[];

static void cd32x_ramcart_fetch(void);
const char *Gens64_TMSS_Bios(void);	/* Gens.cpp: NULL in a movie */

struct STARSCREAM_PROGRAMREGION M68K_Fetch[32] =	/* gens64: 32 entries (r341: 7), for M68K_Set_Rom_Fetch */
{
	{0x000000, 0x3FFFFF, 0},
	{0xFF0000, 0xFFFFFF, 0},
	{0xF00000, 0xF0FFFF, 0},
	{0xEF0000, 0xEFFFFF, 0},
	{-1, -1, 0},
	{-1, -1, 0},
	{-1, -1, 0}
};

/* gens64: code fetch for the mapper of ROMs over 6 MB (Mem_M68k_asm.c): one region per run of
   512 KB windows of 000000-9FFFFF whose pages follow each other, then the Genesis RAM regions.
   Starscream looks the regions up on jumps, so a bank switch takes effect at the next jump. */
/* gens64: Genesis RAM fetch regions from entry n on, then the end marker: r341's FF0000, F00000 and
   EF0000 (mirrors), or with the 2 MB RAM FF0000 and E00000-FEFFFF (Ram_Ext) */
static void ram_fetch(int n)
{
	M68K_Fetch[n].lowaddr = 0xFF0000;
	M68K_Fetch[n].highaddr = 0xFFFFFF;
	M68K_Fetch[n].offset = GA(&Ram_68k[0]) - 0xFF0000;
	n++;
	if (Ram_68k_2MB)
	{
		M68K_Fetch[n].lowaddr = 0xE00000;
		M68K_Fetch[n].highaddr = 0xFEFFFF;
		M68K_Fetch[n].offset = GA(&Ram_Ext[0]) - 0xE00000;
		n++;
	}
	else
	{
		M68K_Fetch[n].lowaddr = 0xF00000;
		M68K_Fetch[n].highaddr = 0xF0FFFF;
		M68K_Fetch[n].offset = GA(&Ram_68k[0]) - 0xF00000;
		n++;
		M68K_Fetch[n].lowaddr = 0xEF0000;
		M68K_Fetch[n].highaddr = 0xEFFFFF;
		M68K_Fetch[n].offset = GA(&Ram_68k[0]) - 0xEF0000;
		n++;
	}
	M68K_Fetch[n].lowaddr = -1;
	M68K_Fetch[n].highaddr = -1;
	M68K_Fetch[n].offset = 0;
}

/* gens64: Genesis code fetch regions after a change of Rom_Mapper's pages or Ram_68k_2MB */
void M68K_Update_Fetch(void)
{
	if (TMSS_Active)
	{
		/* gens64: the TMSS BIOS at 000000 (Mem_M68k_asm.c) */
		M68K_Fetch[0].lowaddr = 0x000000;
		M68K_Fetch[0].highaddr = 0x0007FF;
		M68K_Fetch[0].offset = GA(&Genesis_Rom[0]) - 0x000000;
		ram_fetch(1);
		return;
	}
	if (Rom_Mapper)
	{
		M68K_Set_Rom_Fetch();
		return;
	}
	M68K_Fetch[0].lowaddr = 0x000000;
	M68K_Fetch[0].highaddr = ROM_FETCH_END;
	M68K_Fetch[0].offset = GA(&Rom_Data[0]) - 0x000000;
	if (SF_Type)
	{
		/* gens64: Super Fighter Team boards: the ROM banks */
		SF_Region r[24];
		int i, n = SF_Fetch(r, 24);
		for (i = 0; i < n; i++)
		{
			M68K_Fetch[i].lowaddr = r[i].low;
			M68K_Fetch[i].highaddr = r[i].high;
			M68K_Fetch[i].offset = GA(&Rom_Data[r[i].rom_offset]) - r[i].low;
		}
		ram_fetch(n);
		return;
	}
	if (SVP_On)
	{
		/* gens64: code in the SVP DRAM */
		M68K_Fetch[1].lowaddr = 0x300000;
		M68K_Fetch[1].highaddr = 0x31FFFF;
		M68K_Fetch[1].offset = GA(&svp->dram[0]) - 0x300000;
		ram_fetch(2);
		return;
	}
	ram_fetch(1);
}

void M68K_Set_Rom_Fetch(void)
{
	int n = 0;
	unsigned i = 0;
	if (Rom_Mapper == ROM_MAPPER_PAPRIUM)
	{
		ram_fetch(Paprium_Fetch(M68K_Fetch));	/* the chip's RAM at 000000-00FFFF */
		return;
	}
	while (i < 20)
	{
		unsigned j = i + 1;
		while (j < 20 && Rom_Page[j] == Rom_Page[j - 1] + 0x80000)
			j++;
		M68K_Fetch[n].lowaddr = i << 19;
		M68K_Fetch[n].highaddr = (j << 19) - 1;
		M68K_Fetch[n].offset = GA(&Rom_Data[Rom_Page[i]]) - (i << 19);
		n++;
		i = j;
	}
	ram_fetch(n);
}
		
struct STARSCREAM_DATAREGION M68K_Read_Byte[5] =
{
	{0x000000, 0x3FFFFF, 0, 0},
	{0xFF0000, 0xFFFFFF, 0, 0},
	{0x400000, 0xFEFFFF, 0, 0},
	{-1, -1, 0, 0}
};

struct STARSCREAM_DATAREGION M68K_Read_Word[5] =
{
	{0x000000, 0x3FFFFF, 0, 0},
	{0xFF0000, 0xFFFFFF, 0, 0},
	{0x400000, 0xFEFFFF, 0, 0},
	{-1, -1, 0, 0}
};

struct STARSCREAM_DATAREGION M68K_Write_Byte[] =
{
	{0xFF0000, 0xFFFFFF, 0, 0},
	{0x000000, 0xFEFFFF, 0, 0},
	{-1, -1, 0, 0}
};

struct STARSCREAM_DATAREGION M68K_Write_Word[] =
{
	{0xFF0000, 0xFFFFFF, 0, 0},
	{0x000000, 0xFEFFFF, 0, 0},
	{-1, -1, 0, 0}
};


struct STARSCREAM_PROGRAMREGION S68K_Fetch[] =
{
	{0x000000, 0x07FFFF, 0},
	{-1, -1, 0},
	{-1, -1, 0}
};
		
struct STARSCREAM_DATAREGION S68K_Read_Byte[] =
{
	{0x000000, 0x07FFFF, 0, 0},
	{0x080000, 0xFFFFFF, 0, 0},
	{-1, -1, 0, 0}
};

struct STARSCREAM_DATAREGION S68K_Read_Word[] =
{
	{0x000000, 0x07FFFF, 0, 0},
	{0x080000, 0xFFFFFF, 0, 0},
	{-1, -1, 0, 0}
};

struct STARSCREAM_DATAREGION S68K_Write_Byte[] =
{
	{0x000000, 0x07FFFF, 0, 0},
	{0x080000, 0xFFFFFF, 0, 0},
	{-1, -1, 0, 0}
};

struct STARSCREAM_DATAREGION S68K_Write_Word[] =
{
	{0x000000, 0x07FFFF, 0, 0},
	{0x080000, 0xFFFFFF, 0, 0},
	{-1, -1, 0, 0}
};


/* gens64: the host addresses of the tables above (gaddr, gens64_addr.h: not link-time constants on
   64-bit Windows), as the static initializers of the 32-bit build had them */
static void star_tables_init(void)
{
	static int done;
	if (done) return;
	done = 1;
	M68K_Fetch[1].offset = GA(&Ram_68k[0]) - 0xFF0000;
	M68K_Fetch[2].offset = GA(&Ram_68k[0]) - 0xF00000;
	M68K_Fetch[3].offset = GA(&Ram_68k[0]) - 0xEF0000;
	M68K_Read_Byte[1].userdata = M68K_Read_Word[1].userdata = GADDR_CHECK(Ram_68k, 64 * 1024, "Ram_68k");
	M68K_Write_Byte[0].userdata = M68K_Write_Word[0].userdata = GA(Ram_68k);
	M68K_Read_Byte[2].memorycall = GA(M68K_RB);
	M68K_Read_Word[2].memorycall = GA(M68K_RW);
	M68K_Write_Byte[1].memorycall = GA(M68K_WB);
	M68K_Write_Word[1].memorycall = GA(M68K_WW);
	S68K_Fetch[0].offset = GADDR_CHECK(Ram_Prg, 512 * 1024, "Ram_Prg");
	S68K_Read_Byte[0].userdata = S68K_Read_Word[0].userdata = GA(Ram_Prg);
	S68K_Write_Byte[0].userdata = S68K_Write_Word[0].userdata = GA(Ram_Prg);
	S68K_Read_Byte[1].memorycall = GA(S68K_RB);
	S68K_Read_Word[1].memorycall = GA(S68K_RW);
	S68K_Write_Byte[1].memorycall = GA(S68K_WB);
	S68K_Write_Word[1].memorycall = GA(S68K_WW);
}


void M68K_Reset_Handler()
{
//	Init_Memory_M68K(GENESIS);
}


void S68K_Reset_Handler()
{
//	Init_Memory_M68K(SEGACD);
}


/*** M68K_Init - initialise the main 68K ***/

int M68K_Init(void)
{
	memset(&Context_68K, 0, sizeof(Context_68K));

	star_tables_init();
	Context_68K.s_fetch = Context_68K.u_fetch = Context_68K.fetch = GA(M68K_Fetch);
	Context_68K.s_readbyte = Context_68K.u_readbyte = Context_68K.readbyte = GA(M68K_Read_Byte);
	Context_68K.s_readword = Context_68K.u_readword = Context_68K.readword = GA(M68K_Read_Word);
	Context_68K.s_writebyte = Context_68K.u_writebyte = Context_68K.writebyte = GA(M68K_Write_Byte);
	Context_68K.s_writeword = Context_68K.u_writeword = Context_68K.writeword = GA(M68K_Write_Word);
	Context_68K.resethandler = GA(M68K_Reset_Handler);

	main68k_SetContext(&Context_68K);
	main68k_init();

	return 1;
}


/*** S68K_Init - initialise the sub 68K ***/

int S68K_Init(void)
{
	memset(&Context_68K, 0, sizeof(Context_68K));

	star_tables_init();
	Context_68K.s_fetch = Context_68K.u_fetch = Context_68K.fetch = GA(S68K_Fetch);
	Context_68K.s_readbyte = Context_68K.u_readbyte = Context_68K.readbyte = GA(S68K_Read_Byte);
	Context_68K.s_readword = Context_68K.u_readword = Context_68K.readword = GA(S68K_Read_Word);
	Context_68K.s_writebyte = Context_68K.u_writebyte = Context_68K.writebyte = GA(S68K_Write_Byte);
	Context_68K.s_writeword = Context_68K.u_writeword = Context_68K.writeword = GA(S68K_Write_Word);
	Context_68K.resethandler = GA(S68K_Reset_Handler);

	sub68k_SetContext(&Context_68K);
	sub68k_init();

	return 1;
}


/*** M68K_Reset - general reset of the main 68K CPU ***/

void M68K_Reset(int System_ID, char Hard)
 {
	if (Hard)
	{
		memset(Ram_68k, 0, 64 * 1024);
		memset(Ram_Ext, 0, RAM_EXT_SIZE);	// gens64: 2 MB RAM

		M68K_Fetch[0].lowaddr = 0x000000;
		M68K_Fetch[0].highaddr = ROM_FETCH_END;
		M68K_Fetch[0].offset = GA(&Rom_Data[0]) - 0x000000;

		M68K_Fetch[1].lowaddr = 0xFF0000;
		M68K_Fetch[1].highaddr = 0xFFFFFF;
		M68K_Fetch[1].offset = GA(&Ram_68k[0]) - 0xFF0000;

		if (System_ID == GENESIS)
		{
			M68K_Fetch[2].lowaddr = 0xF00000;
			M68K_Fetch[2].highaddr = 0xF0FFFF;
			M68K_Fetch[2].offset = GA(&Ram_68k[0]) - 0xF00000;
			
			M68K_Fetch[3].lowaddr = 0xEF0000;
			M68K_Fetch[3].highaddr = 0xEFFFFF;
			M68K_Fetch[3].offset = GA(&Ram_68k[0]) - 0xEF0000;

			M68K_Fetch[4].lowaddr = -1;
			M68K_Fetch[4].highaddr = -1;
			M68K_Fetch[4].offset = 0;

			if (Ram_68k_2MB)
				ram_fetch(1);	// gens64: 2 MB RAM
		}
		else if (System_ID == _32X)
		{
			Bank_SH2 = 0;

			M68K_Fetch[2].lowaddr = 0xF00000;
			M68K_Fetch[2].highaddr = 0xF0FFFF;
			M68K_Fetch[2].offset = GA(&Ram_68k[0]) - 0xF00000;
			
			M68K_Fetch[3].lowaddr = 0xEF0000;
			M68K_Fetch[3].highaddr = 0xEFFFFF;
			M68K_Fetch[3].offset = GA(&Ram_68k[0]) - 0xEF0000;
 
			M68K_Fetch[4].lowaddr = -1;
			M68K_Fetch[4].highaddr = -1;
			M68K_Fetch[4].offset = 0;
		}
		else if (System_ID == SEGACD)
		{
			Bank_M68K = 0;

			MS68K_Set_Word_Ram();
 
			M68K_Fetch[3].lowaddr = 0x020000;
			M68K_Fetch[3].highaddr = 0x03FFFF;
			M68K_Set_Prg_Ram();
 
			M68K_Fetch[4].lowaddr = 0xF00000;
			M68K_Fetch[4].highaddr = 0xF0FFFF;
			M68K_Fetch[4].offset = GA(&Ram_68k[0]) - 0xF00000;
			
			M68K_Fetch[5].lowaddr = 0xEF0000;
			M68K_Fetch[5].highaddr = 0xEFFFFF;
			M68K_Fetch[5].offset = GA(&Ram_68k[0]) - 0xEF0000;
 
			M68K_Fetch[6].lowaddr = -1;
			M68K_Fetch[6].highaddr = -1;
			M68K_Fetch[6].offset = 0;
		}
 	}
	if (System_ID == GENESIS)
	{
		if (Hard && Rom_Mapper == ROM_MAPPER_MEGASD)
			MegaSD_Power_On();	/* gens64: the MegaSD's ROM image as loaded */
		if (Hard && Rom_Mapper == ROM_MAPPER_PAPRIUM)
			Paprium_Power_On();	/* gens64 (27.12): the cartridge's chip powers on again */
		Mapper_Reset();	/* gens64: ROMs over 6 MB (nothing otherwise) */
		if (YX5200_On)
			YX5200_Reset();	/* gens64: MP3 player */
		if (MegaSD_CD_On)
			MegaSD_CD_Reset();	/* gens64: the MegaSD's CD audio (25.12) */
		if (SF_Type)
		{
			SF_Reset(Hard);	/* gens64: Super Fighter Team boards */
			M68K_Update_Fetch();
		}
		if (SVP_On)
		{
			SVP_Reset(Hard);	/* gens64: Virtua Racing's DSP */
			if (Hard)
				M68K_Update_Fetch();	/* + the DRAM fetch region */
		}
		if (Hard)
			TMSS_Power_On(Gens64_TMSS_Bios(), 1);	/* gens64: the BIOS at 000000 (CPU > TMSS) */
	}
	else
		TMSS_Off();
 	main68k_reset();
 
 	Init_Memory_M68K(System_ID);
	TMSS_Map();
	if (System_ID == GENESIS || System_ID == _32X)
		Mode1_Map(System_ID == _32X);	/* gens64: Sega CD mode 1: the Sega CD at 400000 (Mem_M68k_asm.c) */
	if (System_ID == SEGACD)
	{
		CD32X_Map();	/* gens64: Sega CD + 32X: the 32X at 800000 and A15100 */
		cd32x_ramcart_fetch();
	}
	{
		/* gens64: Escape 2042: RAM writes through M68K_WB for the prefetch hack (Mem_M68k_asm.c) */
		extern int Gens64_Prefetch_Hack;
		int hack = System_ID == GENESIS && Gens64_Prefetch_Hack;
		M68K_Write_Byte[0].memorycall = hack ? GA(M68K_WB) : 0;
		M68K_Write_Word[0].memorycall = hack ? GA(M68K_WW) : 0;
		M68K_Write_Byte[0].userdata = M68K_Write_Word[0].userdata = hack ? 0 : GA(Ram_68k);
	}
}


/*** S68K_Reset - general reset of the sub 68K CPU ***/

void S68K_Reset(void)
{
	memset(Ram_Prg, 0, 512 * 1024);
	memset(Ram_Word_2M, 0, 256 * 1024);
	memset(Ram_Word_1M, 0, 256 * 1024);

	memset(COMM.Command, 0, 8 * 5);
	memset(COMM.Status, 0, 8 * 5);

	LED_Status = S68K_State = S68K_Mem_WP = S68K_Mem_PM = Ram_Word_State = 0;
	COMM.Flag = Init_Timer_INT3 = Timer_INT3 = Int_Mask_S68K = 0;
	Font_COLOR = Font_BITS = 0;

	MS68K_Set_Word_Ram();

	sub68k_reset();
}




/***   M68K_32X_Mode - modify 32x mode    ***
 *** - Called only during 32X emulation - ***/

void M68K_32X_Mode()
{
	if (CD32X_Mode)
		return;	/* gens64: Sega CD + 32X: no cartridge, the Sega CD's map stays (CD32X_Map) */
//	if (_32X_ADEN && !_32X_RV)			// 32X ON
	if (_32X_ADEN)			// 32X ON
	{
		if (!_32X_RV)		// ROM MOVED
		{
			M68K_Fetch[0].lowaddr = 0x880000;
			M68K_Fetch[0].highaddr = 0x8FFFFF;
			M68K_Fetch[0].offset = GA(&Rom_Data[0]) - 0x880000;

			M68K_Fetch[1].lowaddr = 0x900000;
			M68K_Fetch[1].highaddr = 0x9FFFFF;
			M68K_Set_32X_Rom_Bank();

			M68K_Fetch[2].lowaddr = 0xFF0000;
			M68K_Fetch[2].highaddr = 0xFFFFFF;
			M68K_Fetch[2].offset = GA(&Ram_68k[0]) - 0xFF0000;

			M68K_Fetch[3].lowaddr = 0x00;
			M68K_Fetch[3].highaddr = 0xFF;
			M68K_Fetch[3].offset = GA(&_32X_Genesis_Rom[0]) - 0x000000;

			M68K_Fetch[4].lowaddr = 0xEF0000;
			M68K_Fetch[4].highaddr = 0xEFFFFF;
			M68K_Fetch[4].offset = GA(&Ram_68k[0]) - 0xEF0000;

			M68K_Fetch[5].lowaddr = 0xF00000;
			M68K_Fetch[5].highaddr = 0xF0FFFF;
			M68K_Fetch[5].offset = GA(&Ram_68k[0]) - 0xF00000;
		
			M68K_Fetch[6].lowaddr = -1;
			M68K_Fetch[6].highaddr = -1;
			M68K_Fetch[6].offset = 0;

			M68K_Read_Byte_Table[0] = _32X_M68K_Read_Byte_Table[4 * 2];
			M68K_Read_Word_Table[0] = _32X_M68K_Read_Word_Table[4 * 2];
		}
		else		// ROM NOT MOVED BUT BIOS PRESENT
		{
			M68K_Fetch[0].lowaddr = 0x000100;
			M68K_Fetch[0].highaddr = ROM_FETCH_END;
			M68K_Fetch[0].offset = GA(&Rom_Data[0]) - 0x000000;

			M68K_Fetch[1].lowaddr = 0xFF0000;
			M68K_Fetch[1].highaddr = 0xFFFFFF;
			M68K_Fetch[1].offset = GA(&Ram_68k[0]) - 0xFF0000;

			M68K_Fetch[2].lowaddr = 0x00;
			M68K_Fetch[2].highaddr = 0xFF;
			M68K_Fetch[2].offset = GA(&_32X_Genesis_Rom[0]) - 0x000000;

			M68K_Fetch[3].lowaddr = 0xF00000;
			M68K_Fetch[3].highaddr = 0xF0FFFF;
			M68K_Fetch[3].offset = GA(&Ram_68k[0]) - 0xF00000;
		
			M68K_Fetch[4].lowaddr = 0xEF0000;
			M68K_Fetch[4].highaddr = 0xEFFFFF;
			M68K_Fetch[4].offset = GA(&Ram_68k[0]) - 0xEF0000;

			M68K_Fetch[5].lowaddr = -1;
			M68K_Fetch[5].highaddr = -1;
			M68K_Fetch[5].offset = 0;

			M68K_Read_Byte_Table[0] = _32X_M68K_Read_Byte_Table[4 * 2 + 1];
			M68K_Read_Word_Table[0] = _32X_M68K_Read_Word_Table[4 * 2 + 1];
		}
	}
	else
	{
		M68K_Fetch[0].lowaddr = 0x000000;
		M68K_Fetch[0].highaddr = ROM_FETCH_END;
		M68K_Fetch[0].offset = GA(&Rom_Data[0]) - 0x000000;

		M68K_Fetch[1].lowaddr = 0xFF0000;
		M68K_Fetch[1].highaddr = 0xFFFFFF;
		M68K_Fetch[1].offset = GA(&Ram_68k[0]) - 0xFF0000;

		M68K_Fetch[2].lowaddr = 0xF00000;
		M68K_Fetch[2].highaddr = 0xF0FFFF;
		M68K_Fetch[2].offset = GA(&Ram_68k[0]) - 0xF00000;
		
		M68K_Fetch[3].lowaddr = 0xEF0000;
		M68K_Fetch[3].highaddr = 0xEFFFFF;
		M68K_Fetch[3].offset = GA(&Ram_68k[0]) - 0xEF0000;

		M68K_Fetch[4].lowaddr = -1;
		M68K_Fetch[4].highaddr = -1;
		M68K_Fetch[4].offset = 0;

		M68K_Read_Byte_Table[0] = _32X_M68K_Read_Byte_Table[0];
		M68K_Read_Word_Table[0] = _32X_M68K_Read_Word_Table[0];
	}
}


/*** M68K_Set_32X_Rom_Bank - modify 32x rom bank ***
 ***     - Called only during 32X emulation -    ***/

void M68K_Set_32X_Rom_Bank()
{
	if (CD32X_Mode)
	{
		cd32x_ramcart_fetch();	/* the bank at 900000 */
		return;
	}
	if (_32X_ADEN && !_32X_RV)
	{
		M68K_Fetch[1].offset = GA(&Rom_Data[Bank_SH2 << 20]) - 0x900000;

		M68K_Read_Byte_Table[(9 * 2) + 0] = _32X_M68K_Read_Byte_Table[(Bank_SH2 << 1) + 0];
		M68K_Read_Byte_Table[(9 * 2) + 1] = _32X_M68K_Read_Byte_Table[(Bank_SH2 << 1) + 1];
		M68K_Read_Word_Table[(9 * 2) + 0] = _32X_M68K_Read_Word_Table[(Bank_SH2 << 1) + 0];
		M68K_Read_Word_Table[(9 * 2) + 1] = _32X_M68K_Read_Word_Table[(Bank_SH2 << 1) + 1];
	}
	else
	{


	}
}


/*** M68K_Set_Prg_Ram - modify bank Prg_Ram fetch ***
 ***   - Called only during SEGA CD emulation -   ***/

void M68K_Set_Prg_Ram()
{
	if (SegaCD_Mode1)
		return;	/* gens64 (24.12): mode 1 (a cartridge with the Sega CD): the 68000 runs another fetch list
		   (Genesis / 32X: [2] / [3] are its RAM; a Sega CD 32X cartridge hung with [2] moved here) */
	M68K_Fetch[3].offset = GA(&Ram_Prg[Bank_M68K]) - 0x020000;
}


/*** MS68K_Set_Word_Ram - modify bank Word_Ram fetch ***
 ***    - Called only during SEGA CD emulation -     ***/

void MS68K_Set_Word_Ram(void)
{
	int main_fetch = !SegaCD_Mode1;	/* gens64: as M68K_Set_Prg_Ram */
	struct STARSCREAM_PROGRAMREGION keep = M68K_Fetch[2];
	switch(Ram_Word_State)
	{
		case 0:		// Mode 2M -> Assigned to Main CPU
			M68K_Fetch[2].lowaddr = 0x200000;
			M68K_Fetch[2].highaddr = 0x23FFFF;
			M68K_Fetch[2].offset = GA(&Ram_Word_2M[0]) - 0x200000;

//			S68K_Fetch[1].lowaddr = -1;
//			S68K_Fetch[1].highaddr = -1;		
//			S68K_Fetch[1].offset = 0;

			S68K_Fetch[1].lowaddr = 0x080000;		// why not after all...
			S68K_Fetch[1].highaddr = 0x0BFFFF;		
			S68K_Fetch[1].offset = GA(&Ram_Word_2M[0]) - 0x080000;
			break;

		case 1:		// Mode 2M -> Assigned to Sub CPU
//			M68K_Fetch[2].lowaddr = -1;
//			M68K_Fetch[2].highaddr = -1;
//			M68K_Fetch[2].offset = 0;

			M68K_Fetch[2].lowaddr = 0x200000;		// why not after all...
			M68K_Fetch[2].highaddr = 0x23FFFF;
			M68K_Fetch[2].offset = GA(&Ram_Word_2M[0]) - 0x200000;

			S68K_Fetch[1].lowaddr = 0x080000;
			S68K_Fetch[1].highaddr = 0x0BFFFF;		
			S68K_Fetch[1].offset = GA(&Ram_Word_2M[0]) - 0x080000;
			break;

		case 2:		// Mode 1M -> Bank 0 to Main CPU
			M68K_Fetch[2].lowaddr = 0x200000;			// Bank 0
			M68K_Fetch[2].highaddr = 0x21FFFF;
			M68K_Fetch[2].offset = GA(&Ram_Word_1M[0]) - 0x200000;

			S68K_Fetch[1].lowaddr = 0x0C0000;			// Bank 1
			S68K_Fetch[1].highaddr = 0x0DFFFF;		
			S68K_Fetch[1].offset = GA(&Ram_Word_1M[0x20000]) - 0x0C0000;
			break;

		case 3:		// Mode 1M -> Bank 0 to Sub CPU
			M68K_Fetch[2].lowaddr = 0x200000;			// Bank 1
			M68K_Fetch[2].highaddr = 0x21FFFF;
			M68K_Fetch[2].offset = GA(&Ram_Word_1M[0x20000]) - 0x200000;

			S68K_Fetch[1].lowaddr = 0x0C0000;			// Bank 0
			S68K_Fetch[1].highaddr = 0x0DFFFF;		
			S68K_Fetch[1].offset = GA(&Ram_Word_1M[0]) - 0x0C0000;
			break;
	}
	if (!main_fetch)
		M68K_Fetch[2] = keep;
}


/*** M68K_Reset_CPU - just reset the main 68K cpu ***/

void M68K_Reset_CPU()
{
	main68k_reset();
}


/*** S68K_Reset_CPU - just reset the sub 68K cpu ***/

void S68K_Reset_CPU()
{
	sub68k_reset();
}

/* gens64 (25.12): Sega CD + 32X with the RAM cartridge: the 68000 runs code from it (400000, and 880000 /
   900000 with the 32X on): fetch entries after the Sega CD's (Mem_M68k_asm.c, CD32X_Map) */
static void cd32x_ramcart_fetch(void)
{
	int n = 0;
	if (!CD32X_RamCart)
		return;
	while (n < 24 && M68K_Fetch[n].lowaddr != (unsigned) -1)
	{
		if (M68K_Fetch[n].lowaddr == 0x400000 || M68K_Fetch[n].lowaddr == 0x880000 || M68K_Fetch[n].lowaddr == 0x900000)
			break;
		n++;
	}
	M68K_Fetch[n].lowaddr = 0x400000;
	M68K_Fetch[n].highaddr = 0x7FFFFF;
	M68K_Fetch[n].offset = GA(&CD32X_Cart68k[0]) - 0x400000;
	M68K_Fetch[n + 1].lowaddr = 0x880000;
	M68K_Fetch[n + 1].highaddr = 0x8FFFFF;
	M68K_Fetch[n + 1].offset = GA(&CD32X_Cart68k[0]) - 0x880000;
	M68K_Fetch[n + 2].lowaddr = 0x900000;
	M68K_Fetch[n + 2].highaddr = 0x9FFFFF;
	M68K_Fetch[n + 2].offset = GA(&CD32X_Cart68k[(Bank_SH2 & 3) << 20]) - 0x900000;
	M68K_Fetch[n + 3].lowaddr = -1;
	M68K_Fetch[n + 3].highaddr = -1;
	M68K_Fetch[n + 3].offset = 0;
}
