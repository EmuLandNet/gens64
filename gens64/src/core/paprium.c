/* gens64: Paprium (WaterMelon, T-574120-00): the cartridge's processor.

   The chip runs the Little-Man Firmware (paprium_lm.c, docs/paprium-lm.md): a model of the cart's NEORV32 and
   FPGA after the Paprium cores for MiSTer and Analogue Pocket. This file is what the rest of the emulator calls
   (paprium.h, Rom_Mapper == 3): it hands everything to paprium_lm.c and keeps the cart's TMSS register.

   gens64 (28.12): the high-level emulation ported from a Genesis Plus GX fork ("Project Little Man", 27.12 and
   before) is gone, with CPU > Paprium: Little-Man Firmware. Without the firmware file the game does not start
   (the console reads 0 at 000000-00FFFF and waits there); a message says where to choose the file. */

#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "gens64_addr.h"
#include "ym_audio.h"	/* Audio_Heard_Freeze */
#include "Star_68k.h"
#include "paprium.h"
#include "paprium_lm.h"
#include "psg.h"
#include "core_host.h"

void M68K_Set_Rom_Fetch(void);

extern unsigned char Rom_Data[];
extern unsigned int Rom_Size, Rom_Mask;

/* the console's side without the firmware: 000000-00FFFF reads 0 (the reset vector 0: the 68000 runs ori.b #0,d0
   at 000000 for ever, a black screen) */
static const uint16_t no_chip[0x8000];

static int tmss;	/* A14101: the chip's register (saved) */

#define NOFW_STATE_SIZE 16	/* "PAPR" and the TMSS register */

void Paprium_Frame(int pal, int sound)
{
	(void)pal;
	(void)sound;
	if (LM_Active())
		LM_Frame();
}

void Paprium_Mix(int **buf, int length)
{
	if (Audio_Heard_Freeze)
		return;	/* 28.12: a frame ahead (Latency Compensation) */
	int vol = Datenmeister_Enable ? DatenmeisterVol : 0;	/* Sound > DT (Paprium), Volume Control: the output only */
	if (vol > 0 && LM_Active())
		LM_Mix(buf, length, vol);
}

void Paprium_Close(void)
{
	LM_Close();
}

/* ======================= memory ======================= */

/* 000000-9FFFFF without the firmware: 0 below 010000, then the ROM, linear; writes go nowhere */
static unsigned int read_byte(unsigned int a)
{
	if (a < 0x10000)
		return 0;
	return Rom_Data[(a & Rom_Mask) ^ 1];
}
static unsigned int read_word(unsigned int a)
{
	if (a < 0x10000)
		return 0;
	return *(uint16_t *)(Rom_Data + (a & Rom_Mask & ~1u));
}
static void write_byte(unsigned int a, unsigned int d)
{
	(void)a;
	(void)d;
}

/* A00000-A7FFFF read and A00000-AFFFFF write: A14101 is a register of the chip (TMSS) */
typedef unsigned int (*rd_fn)(unsigned int);
typedef void (*wr_fn)(unsigned int, unsigned int);
static rd_fn io_read_byte;
static wr_fn io_write_byte;
static unsigned int io_rb(unsigned int a)
{
	if (a == 0xA14101)
		return (unsigned int)tmss & 0xFF;
	return io_read_byte(a);
}
static void io_wb(unsigned int a, unsigned int d)
{
	if (a == 0xA14101)
	{
		tmss = (int)(d & 0xFF);
		return;
	}
	io_write_byte(a, d);
}

void Paprium_Install(void **rb, void **rw, void **wb, void **ww)
{
	int i;
	for (i = 0; i < 20; i++)
	{
		rb[i] = (void *)read_byte;
		rw[i] = (void *)read_word;
	}
	wb[0] = (void *)write_byte;
	ww[0] = (void *)write_byte;
	if (LM_Active())
		LM_Install(rb, rw, wb, ww);
	if (rb[20] != (void *)io_rb)
	{
		io_read_byte = (rd_fn)rb[20];
		rb[20] = (void *)io_rb;
	}
	if (wb[10] != (void *)io_wb)
	{
		io_write_byte = (wr_fn)wb[10];
		wb[10] = (void *)io_wb;
	}
}

int Paprium_Fetch(struct STARSCREAM_PROGRAMREGION *f)
{
	if (LM_Active())
		return LM_Fetch(f);
	f[0].lowaddr = 0x000000;
	f[0].highaddr = 0x00FFFF;
	f[0].offset = GA(no_chip);
	f[1].lowaddr = 0x010000;
	f[1].highaddr = 0x7FFFFF;
	f[1].offset = GA(Rom_Data);
	f[2].lowaddr = 0x800000;	/* mirror */
	f[2].highaddr = 0x9FFFFF;
	f[2].offset = GA(Rom_Data) - 0x800000;
	return 3;
}

unsigned int Paprium_DMA_Word(unsigned int a)
{
	if (LM_Active())
		return LM_DMA_Word(a);
	return read_word(a & 0xFFFFFE);
}

/* ======================= setup ======================= */

int Paprium_Detect(void)
{
	static const char id[] = "T-574120-00";
	int i;
	if (Rom_Size < 0x800000)
		return 0;
	for (i = 0; i < 11; i++)
		if (Rom_Data[(0x183 + i) ^ 1] != (uint8_t)id[i])
			return 0;
	LM_Detect();	/* the next reset is a power-on */
	return 1;
}

void Paprium_Power_On(void)
{
	LM_Power_Next();
}

/* emulator check at 8A4F4 -> BCC82: writes F0FF to CRAM and reads it back. The real VDP keeps only the colour bits
   (Genesis Plus GX too); Gens returns the whole word, the game then takes itself for an emulator. Here the check
   always answers "real console" (moveq #0,d0; rts) */
static void patch_emulator_check(void)
{
	*(uint16_t *)(Rom_Data + 0x8a4f4) = 0x7000;
	*(uint16_t *)(Rom_Data + 0x8a4f6) = 0x4e75;
}

void Paprium_Reset(void)
{
	int power = LM_Power_Pending();
	/* the minigame plays PSG notes straight from the 68000: a reset between a note and its release left the
	   channel sounding (the reset button doesn't reset the PSG); silence the four PSG channels on every boot */
	PSG_Write(0x9F); PSG_Write(0xBF); PSG_Write(0xDF); PSG_Write(0xFF);
	tmss = 1;
	if (LM_Reset())
		patch_emulator_check();
	else if (power)
		Core_Message("Paprium", "Paprium needs the Little-Man Firmware: choose it in Options > BIOS Files.");
	M68K_Set_Rom_Fetch();
}

/* ======================= savestate ======================= */

int Paprium_State_Size(void)
{
	return LM_Active() ? LM_State_Size() : NOFW_STATE_SIZE;
}

void Paprium_Save(unsigned char *data)
{
	if (LM_Active())
	{
		LM_Save(data);
		return;
	}
	memset(data, 0, NOFW_STATE_SIZE);
	memcpy(data, "PAPR", 4);
	data[4] = (unsigned char)tmss;
}

void Paprium_Load(const unsigned char *data)
{
	if (LM_Active())
	{
		LM_Load(data);
		return;
	}
	if (!memcmp(data, "PAPR", 4))
		tmss = data[4];
}
