/* gens64: Paprium (WaterMelon, T-574120-00), low level: the cartridge's chip as the Little-Man Firmware runs it.

   The Paprium team (Analogue Pocket and MiSTer cores) rebuilt the cart's chip as firmware for a NEORV32 soft CPU
   (RV32IM + Zicsr) inside the cart FPGA, and published the interface between them: docs/MCU_INTERFACE.md (v1.3),
   docs/CART_FPGA_SPEC.md, docs/BOOT_SPEC.md and docs/FAFRIUM.md of github.com/thekoalakoa/paprium-pocket, and the
   RTL of their MiSTer core (rtl/PAPRIUM). This file is a model of that MCU and of the cart FPGA around it, written
   from those documents, so that the firmware file little_man_firmware.bin (which the user supplies) runs as on the
   cart:

   - the MCU: RV32IM, the CSRs the firmware uses, NEORV32 1.4.8.1's interrupt buffer (a line latched while its
     mie bit is set, cleared when taken: the firmware's rule "flush mie after an ack" depends on it), the cycle
     costs of the MCU fast path (MCU_INTERFACE section 20);
   - the bus: IROM, WRAM (with its lock map), RAMDP (the 68000's $0000-$1FFF) with its byte view, the SDRAM
     workspace, the ROM (word and byte views), the battery, the Pocket SRAM, CRAM, XLINK, the register file, FPGAIO
     (CTRL, CAUSE, the timer, MSIP, the stream, stamps, WLOCK, VSCNT, the sprite decoder, FEAT), GPIO and SYSINFO;
   - the console side: RAMDP, the register page $1FE0-$1FFF, the FM bank XOR at $2000-$7FFF, the stream window at
     $C000-$FFFF (each read takes the next word), mailboxes A ($1FEC) and B ($1FEA) and the busy bit;
   - the sprite decoder (the FPGA's 0x80 unpacker and its load-list queue), done at once at START;
   - the synth (region 0x06): its registers only, for now (no sound): STATUS reads 0, so the firmware never waits.

   Time: the MCU clock is the console's master clock (53.693175 MHz NTSC; on a PAL console the firmware's clock
   is kept, so it runs 0.9 % faster than the PAL MCLK); MCU cycles = 68000 cycles x 7. The MCU runs behind the
   68000 and catches up on every access the 68000 makes to the cart's chip (RAMDP, registers, window) and at the
   end of each frame. All of it comes from the 68000's cycle count, so a movie or netplay plays back the same.

   This file follows the documents and RTL above, which are GPL-3.0-or-later; it is GPL-3.0-or-later too (Gens is
   GPL-2.0-or-later, so the program as a whole is then GPL-3.0). */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "gens64_addr.h"
#include "Star_68k.h"
#include "paprium.h"
#include "paprium_lm.h"

extern unsigned char Rom_Data[];
extern unsigned int Rom_Size, Rom_Mask;
extern unsigned char SRAM[64 * 1024];
extern unsigned int M68K_Speed;
extern int VDP_Num_Lines, VDP_Num_Vis_Lines;
extern int CPU_Mode, Game_Mode;
unsigned int main68k_readOdometer(void);
void Core_Info(const char *text);


/* ======================= memories ======================= */

#define IROM_SIZE	0x16000		/* 88 KB (FEAT IROM = 88) */
#define WRAM_SIZE	0xC000		/* 48 KB */
#define RAMDP_SIZE	0x2000
#define WS_SIZE		0x200000	/* SDRAM workspace */
#define BAT_SIZE	0x2000		/* battery (the cart's M24C64) */
#define XRAM_SIZE	0x40000		/* Pocket SRAM */
#define CRAM_SIZE	0x400000	/* CRAM die 0 window */
#define BANK_IMAGE	0x152100	/* the sound cache image: HDR + BANK (CRAM 0x000000-0x1520FF) */
#define BAT_OFFSET	0x2000		/* the battery in Gens's SRAM (the high-level code's saves use 0x0000-0x1DFF) */

#define CLK_HZ		53693175u
#define FEAT_WORD	0x00580047u	/* CACHE, BAR, SYNTH, GS3; IROM 88 KB */
#define IFACE_ID	0x50490103u

/* byte order (little-endian host): MCU byte A of the RAMDP = mem[A], and the 68000 word at A = *(uint16_t *)(mem + A)
   (MCU halfword at A = 68000 word A). The same for the workspace and the ROM word view (Rom_Data is byteswapped
   that way). CRAM, the SRAM, the battery, IROM and WRAM are plain MCU bytes. */
static uint8_t irom[0x20000];
static uint8_t wram[0x10000];
static uint8_t ramdp[RAMDP_SIZE];
static uint8_t *ws;
static uint8_t *xram;
static uint8_t *cram;
#define bat (SRAM + BAT_OFFSET)

/* the bank image after the first-boot unpack (kept for the session and in a file beside the firmware) */
static uint8_t *bank_image;
static int bank_image_ok;

/* the firmware file in memory order */
static uint8_t fw_irom[IROM_SIZE], fw_wram[0x8000], fw_sram[0x10000];
static uint32_t fw_sram_len;
static char fw_loaded_path[1024];

/* ======================= state (saved) ======================= */

typedef struct lm_t
{
	char magic[8];
	/* the MCU */
	uint32_t x[32], pc;
	uint32_t mstatus, mie, mtvec, mscratch, mepc, mcause, mtval, irq_buf;
	uint32_t mcounteren, mcountinhibit, gpio_out, pad0;
	uint64_t cycles;		/* MCU clock since power-on */
	uint64_t mcycle_base;		/* mcycle = cycles - mcycle_base */
	uint64_t instret;
	uint64_t timer_base;		/* TIMER = cycles - timer_base (0 at every reset) */
	/* FPGAIO */
	uint32_t ctrl, cause, msip, tcmp, ten, stamp_a, stamp_b, wlock, vscnt;
	/* the register file and the stream */
	uint32_t r_e4, r_e6, r_ea, r_ec, guard, stream_valid, window_en, mini_view, remaining, sptr;
	/* the sprite decoder */
	uint32_t dec_q[16], dec_depth, dec_hi, dec_base, dec_stat, dec_words, dec_go_cnt;
	uint8_t dec_ring[256];
	/* XLINK */
	uint32_t xcfg, cache, cache_loaded, bar, xlink_misc[8];
	/* the synth: the global registers (0x000-0x3FF) and the voice / SFX windows (0x400-0x9FF) */
	uint32_t sy[0x280];
	uint32_t arr, done, seqlat;
	/* time: MCU cycle fb corresponds to 68000 cycle fo of the current frame (unscaled) */
	uint64_t fb;
	uint32_t fo;
	uint32_t released;
	uint32_t pad1[16];
} lm_t;

static lm_t lm;
static int lm_on;		/* the firmware runs this session (decided at power-on) */
static int lm_power_pending;	/* the next reset is a power-on */

/* ======================= small helpers ======================= */

#include <stdarg.h>
static void lm_dbg(const char *fmt, ...)
{
	FILE *f = fopen(getenv("GENS64_PAPRIUM_LM_DEBUG"), "a");
	va_list ap;
	if (!f)
		return;
	va_start(ap, fmt);
	vfprintf(f, fmt, ap);
	va_end(ap);
	fclose(f);
}

static inline uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static inline void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static inline uint16_t rd16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static inline void wr16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }

/* a load of size n (1, 2, 4) at byte offset o from a 32-bit register value */
static inline uint32_t lane_read(uint32_t w, uint32_t a, int n)
{
	w >>= (a & 3) * 8;
	return n == 4 ? w : n == 2 ? (w & 0xFFFF) : (w & 0xFF);
}
/* the 4-bit byte enables and the data on the bus of a store (NEORV32 replicates a byte / halfword) */
static inline uint32_t lanes_of(uint32_t a, int n)
{
	return n == 4 ? 0xF : n == 2 ? (0x3u << (a & 2)) : (0x1u << (a & 3));
}
static inline uint32_t bus_data(uint32_t v, int n)
{
	return n == 4 ? v : n == 2 ? ((v & 0xFFFF) * 0x10001u) : ((v & 0xFF) * 0x01010101u);
}
static inline uint32_t merge_lanes(uint32_t old, uint32_t d, uint32_t lanes)
{
	uint32_t m = (lanes & 1 ? 0xFFu : 0) | (lanes & 2 ? 0xFF00u : 0) | (lanes & 4 ? 0xFF0000u : 0) | (lanes & 8 ? 0xFF000000u : 0);
	return (old & ~m) | (d & m);
}

static inline uint32_t timer_now(void) { return (uint32_t)(lm.cycles - lm.timer_base); }

/* ======================= interrupts ======================= */

#define MIP_MSI (1u << 3)
#define MIP_MTI (1u << 7)
#define MIP_MEI (1u << 11)

static uint32_t irq_lines;	/* the three levels (MIP bits) */
static uint64_t timer_fire;	/* the cycle the timer level rises (TEN set, not reached yet), else ~0 */

static void update_lines(void)
{
	uint32_t l = 0;
	if ((lm.cause & 0xF) || ((lm.cause & 0x10) && (lm.ctrl & 0x40)))
		l |= MIP_MEI;
	if (lm.msip)
		l |= MIP_MSI;
	timer_fire = ~0ull;
	if (lm.ten)
	{
		int32_t d = (int32_t)(timer_now() - lm.tcmp);
		if (d >= 0)
			l |= MIP_MTI;
		else
			timer_fire = lm.cycles + (uint32_t)(-d);
	}
	irq_lines = l;
}

/* ======================= the 68000's view helpers ======================= */

static inline unsigned rom_word(uint32_t a)
{
	return rd16(Rom_Data + (a & Rom_Mask & ~1u));
}
static inline unsigned rom_byte68(uint32_t a)	/* ROM byte a (68000 order) */
{
	return Rom_Data[(a & Rom_Mask) ^ 1];
}

/* the console model the cart reports (CART_FPGA_SPEC 3.4: $1FE4 bits 8-10 the model, bit 6 "unknown console"):
   Genesis on an American console, Mega Drive otherwise. (27.12: bit 6 set by mistake for Genesis made the game
   take the console for an unknown one, and then skip frames at random at the start of every scene.) */
static inline uint32_t console_model(void)
{
	return (Game_Mode && !CPU_Mode) ? 1 : 0;
}

/* ======================= the sprite decoder ======================= */

/* the FPGA's 0x80 unpacker on the queued entries, last pushed first, into the workspace from DEC_BASE; then GO */
static void dec_start(void)
{
	uint32_t base = lm.dec_base & 0x1FFFFE, o = 0;
	int i;
	if (!lm.dec_depth)
		return;
	lm.sptr = base;
	for (i = (int)lm.dec_depth - 1; i >= 0; i--)
	{
		uint32_t a = lm.dec_q[i] & 0x7FFFFE, guard = 0;
		if (rom_byte68(a) != 0x80)
		{
			lm.dec_stat |= 1u << 17;	/* BADTYPE */
			continue;
		}
		a++;
		for (;;)
		{
			unsigned t = rom_byte68(a++), n = t & 0x3F, k, v, d;
			if (++guard > 0x100000)
				break;
			switch (t >> 6)
			{
			case 0:
				if (!n)
					goto entry_done;
				for (k = 0; k < n; k++)
				{
					v = rom_byte68(a++);
					ws[((base + o) & (WS_SIZE - 1)) ^ 1] = (uint8_t)v;
					lm.dec_ring[o & 0xFF] = (uint8_t)v;
					o++;
				}
				break;
			case 1:
				v = rom_byte68(a++);
				for (k = 0; k < n; k++)
				{
					ws[((base + o) & (WS_SIZE - 1)) ^ 1] = (uint8_t)v;
					lm.dec_ring[o & 0xFF] = (uint8_t)v;
					o++;
				}
				break;
			case 2:
				d = rom_byte68(a++);
				if (!d)
				{
					if (n)
						lm.dec_stat |= 1u << 18;	/* D0 */
					break;
				}
				for (k = 0; k < n; k++)
				{
					if (d > o)
						lm.dec_stat |= 1u << 19;	/* PRE */
					v = lm.dec_ring[(o - d) & 0xFF];
					ws[((base + o) & (WS_SIZE - 1)) ^ 1] = (uint8_t)v;
					lm.dec_ring[o & 0xFF] = (uint8_t)v;
					o++;
				}
				break;
			case 3:
				for (k = 0; k < n; k++)
				{
					ws[((base + o) & (WS_SIZE - 1)) ^ 1] = 0;
					lm.dec_ring[o & 0xFF] = 0;
					o++;
				}
				break;
			}
		}
entry_done:;
	}
	lm.dec_depth = 0;
	lm.dec_words = (o + 1) >> 1;
	lm.dec_stat |= 1u << 11;	/* DONE */
	lm.dec_go_cnt++;
	/* GO: the words decoded (the window delivered none yet) */
	lm.remaining = o >> 1;
	lm.stream_valid = lm.remaining != 0;
	if (lm.remaining)
		lm.guard = 0;
}

static void dec_f2(uint32_t v)
{
	if (v == 0x8000)
	{
		lm.dec_stat &= ~(1u << 11);
		dec_start();
	}
	/* STOP (0, or bits 15:14 = 11): no run is ever in progress here */
}
static void dec_f4(uint32_t v) { lm.dec_hi = v & 0x7F; }
static void dec_f6(uint32_t v)
{
	if (v & 1)
	{
		lm.dec_depth = 0;	/* CLEAR */
		return;
	}
	if (lm.dec_depth >= 16)
	{
		lm.dec_stat |= 1u << 16;	/* OVF */
		return;
	}
	lm.dec_q[lm.dec_depth++] = (lm.dec_hi << 16) | (v & 0xFFFE);
}

/* ======================= the register file (MCU side, 0x0B00_0000) ======================= */

static uint32_t regs_read(uint32_t a)
{
	switch ((a >> 2) & 7)
	{
	case 1: return (lm.r_e6 << 16) | lm.r_e4;
	case 2: return lm.r_ea << 16;
	case 3: return lm.r_ec;
	default: return 0;
	}
}

static void regs_write(uint32_t a, uint32_t d, uint32_t lanes)
{
	int lo = (lanes & 3) != 0, hi = (lanes & 12) != 0;
	uint32_t vlo = d & 0xFFFF, vhi = d >> 16;
	switch ((a >> 2) & 7)
	{
	case 1:
		lm.r_e4 = merge_lanes(lm.r_e4, d, lanes & 3) & 0xFFFF;
		lm.r_e6 = merge_lanes(lm.r_e6, d >> 16, (lanes >> 2) & 3) & 0xFFFF;
		break;
	case 2:
		if (hi)
		{
			lm.r_ea = merge_lanes(lm.r_ea, vhi, (lanes >> 2) & 3) & 0xFFFF;
			lm.guard = 0;
		}
		if (lo)
		{
			if (vlo & 1)
				lm.window_en = 1;
			else if (vlo == 0)
			{
				if (lm.window_en)
					lm.stream_valid = 0;
				lm.window_en = 0;
				lm.mini_view = 1;
			}
		}
		break;
	case 3:
		if (lo)
			lm.r_ec = merge_lanes(lm.r_ec, d, lanes & 3) & 0xFFFF;
		if (hi && vhi == 0xAF5B)
		{
			if (lm.window_en)
				lm.stream_valid = 0;
			lm.window_en = 0;
			lm.mini_view = 1;
		}
		break;
	case 4:
		if (hi)
		{
			if (vhi == 0 || (vhi & 0x8000))
			{
				lm.stream_valid = 0;
				lm.guard = 0;
			}
			dec_f2(vhi);
		}
		break;
	case 5:
		if (lo)
			dec_f4(vlo);
		if (hi)
			dec_f6(vhi);
		break;
	}
}

/* ======================= FPGAIO (0x0100_0000) ======================= */

static uint32_t fpgio_read(uint32_t a)
{
	switch ((a >> 2) & 31)
	{
	case 0: return ((lm.cause & 1) << 15) | (lm.ctrl & 0xFF);
	case 2: return lm.sptr & 0x1FFFFF;
	case 7: return (lm.stream_valid << 31) | (lm.remaining & 0x1FFFFF);
	case 8: return lm.cause & 0x1F;
	case 9: return lm.msip;
	case 10: return timer_now();
	case 11: return lm.tcmp;
	case 12: return lm.ten;
	case 13: return lm.stamp_b;
	case 14: return lm.stamp_a;
	case 15: return lm.wlock;
	case 16: return lm.vscnt & 0xFFFF;
	case 17: return lm.dec_base & 0x1FFFFE;
	case 18: return lm.dec_stat | (lm.dec_depth & 31);
	case 19: return lm.dec_words;
	case 20: return 0x80000000u | 100;
	case 21: return 0x7FFFFFFF;
	case 22: return 0;
	case 23: return FEAT_WORD;
	default: return 0xFFFFFFFF;
	}
}

static void fpgio_write(uint32_t a, uint32_t d, uint32_t lanes)
{
	switch ((a >> 2) & 31)
	{
	case 0:
		if (lanes & 1)
			lm.ctrl = d & 0xFF;
		break;
	case 2:
		lm.sptr = d & 0x1FFFFF;
		break;
	case 6:
		if ((lanes & 1) && (d & 1))
			lm.cause &= ~1u;
		break;
	case 7:
		lm.remaining = d & 0x1FFFFF;
		lm.stream_valid = lm.remaining != 0;
		if (lm.remaining)
			lm.guard = 0;
		break;
	case 8:
		if (lanes & 1)
			lm.cause &= ~(d & 0x1F);
		break;
	case 9:
		if (lanes & 1)
			lm.msip = d & 1;
		break;
	case 11:
		lm.tcmp = merge_lanes(lm.tcmp, d, lanes);
		break;
	case 12:
		if (lanes & 1)
			lm.ten = d & 1;
		break;
	case 15:
		lm.wlock |= d & ((lanes & 1 ? 0xFFu : 0) | (lanes & 2 ? 0xFF00u : 0) | (lanes & 4 ? 0x1F0000u : 0));
		break;
	case 17:
		lm.dec_base = d & 0x1FFFFE;
		break;
	case 18:
		lm.dec_stat &= ~(d & 0x3F0000u);
		break;
	}
	update_lines();
}

/* ======================= XLINK (0x0A00_0000) ======================= */

static void bank_image_save(void);

static uint32_t xlink_read(uint32_t a)
{
	switch ((a >> 2) & 31)
	{
	case 0x00: return lm.xcfg;
	case 0x01: return 0x58524D32;	/* 'XRM2' */
	case 0x07: return 1;		/* CRAM initialised */
	case 0x0A: case 0x0B: case 0x0C: case 0x0F: return lm.xlink_misc[(a >> 2) & 7];
	case 0x10: return lm.cache;
	case 0x11: return lm.cache_loaded;
	case 0x12: return lm.bar | (320u << 16);
	default: return 0;
	}
}

static void xlink_write(uint32_t a, uint32_t d, uint32_t lanes)
{
	switch ((a >> 2) & 31)
	{
	case 0x00: lm.xcfg = merge_lanes(lm.xcfg, d, lanes); break;
	case 0x0A: case 0x0B: case 0x0C: case 0x0F:
		lm.xlink_misc[(a >> 2) & 7] = merge_lanes(lm.xlink_misc[(a >> 2) & 7], d, lanes);
		break;
	case 0x10:
		if (!(lm.cache & 0x80000000u))
		{
			lm.cache = merge_lanes(lm.cache, d, lanes) & 0x807FFFFFu;
			if ((lm.cache & 0x80000000u) && (lm.cache & 0x7FFFFF) == BANK_IMAGE)
				bank_image_save();
		}
		break;
	case 0x12: lm.bar = merge_lanes(lm.bar, d, lanes) & 0x800007FFu; break;
	}
}

/* ======================= the synth (0x0600_0000): registers only ======================= */

static void synth_reset(void)
{
	memset(lm.sy, 0, 0x100 * 4);
	lm.sy[0x044 / 4] = CLK_HZ / 200;
	lm.arr = lm.done = lm.seqlat = 0;
}

static uint32_t synth_read(uint32_t a)
{
	uint32_t o = a & 0xFFC;
	if (o >= 0xA00)
		return 0;
	if (o >= 0x400)
		return lm.sy[0x100 + ((o - 0x400) >> 2)];
	switch (o)
	{
	case 0x000: return 0x53350001;
	case 0x024: return 0;
	case 0x028: return (lm.done << 16) | (lm.arr & 0xFFFF);
	case 0x02C: return lm.done & 0xFFFF;
	case 0x030: return 0;
	case 0x034: return 0;
	case 0x040: return 0;
	case 0x048: return lm.seqlat;
	case 0x004: case 0x008: case 0x00C: case 0x010: case 0x014: case 0x018: case 0x01C: case 0x020:
	case 0x038: case 0x03C: case 0x044: case 0x04C:
		return lm.sy[o >> 2];
	default: return 0;
	}
}

static void synth_write(uint32_t a, uint32_t d, uint32_t lanes)
{
	uint32_t o = a & 0xFFC;
	if (o >= 0xA00)
		return;
	if (o >= 0x400)
	{
		uint32_t *p = &lm.sy[0x100 + ((o - 0x400) >> 2)];
		*p = merge_lanes(*p, d, lanes);
		return;
	}
	switch (o)
	{
	case 0x02C: lm.done = merge_lanes(lm.done, d, lanes) & 0xFFFF; break;
	case 0x040: break;
	case 0x004:
	{
		uint32_t v = merge_lanes(lm.sy[1], d, lanes);
		uint32_t mode = v & 3, half = 0, nblk = (lm.sy[0x04C / 4] >> 8) & 15;
		lm.sy[1] = v & 0xFFFF000Fu;
		if (mode == 1 || (mode == 2 && (v & 4)))
			half = 960, nblk = 6;
		else if (mode == 2)
			half = 800, nblk = 5;
		lm.sy[0x04C / 4] = (half << 16) | (nblk << 8) | 0xFF;
		break;
	}
	case 0x008: case 0x00C: case 0x010: case 0x014: case 0x018: case 0x01C: case 0x020:
	case 0x038: case 0x03C: case 0x044:
		lm.sy[o >> 2] = merge_lanes(lm.sy[o >> 2], d, lanes);
		break;
	}
}

/* ======================= the bus ======================= */

static int bus_fault;		/* set by an access that the NEORV32 ends in a bus fault (no ack) */

/* WRAM: KB 11-26 and 48-63 locked, KB 27-47 by WLOCK */
static inline int wram_locked(uint32_t a)
{
	uint32_t k = (a & 0xFFFF) >> 10;
	if ((k >= 11 && k <= 26) || k >= 48)
		return 1;
	if (k >= 27 && k <= 47)
		return (lm.wlock >> (k - 27)) & 1;
	return 0;
}

static uint32_t bus_read(uint32_t a, int n)
{
	uint32_t r = a >> 24;
	switch (r)
	{
	case 0x00:
		lm.cycles += 5;
		a &= 0x1FFFF;
		return n == 4 ? rd32(irom + a) : n == 2 ? rd16(irom + a) : irom[a];
	case 0x80:
		lm.cycles += 5;
		a &= 0xFFFF;
		return n == 4 ? rd32(wram + a) : n == 2 ? rd16(wram + a) : wram[a];
	case 0x01:
		lm.cycles += 7;
		return lane_read(fpgio_read(a), a, n);
	case 0x02:
		lm.cycles += 7;
		if (a & 0x800000)	/* the byte view: MCU byte A = 68000 byte A */
		{
			uint32_t w = 0, i, b = a & 0x1FFC;
			for (i = 0; i < 4; i++)
				w |= (uint32_t)ramdp[(b + i) ^ 1] << (8 * i);
			return lane_read(w, a, n);
		}
		a &= 0x1FFF;
		return n == 4 ? rd32(ramdp + a) : n == 2 ? rd16(ramdp + a) : ramdp[a];
	case 0x03:
		lm.cycles += n == 4 ? 15 : 11;
		a &= WS_SIZE - 1;
		return n == 4 ? rd32(ws + a) : n == 2 ? rd16(ws + a) : ws[a];
	case 0x04:
		lm.cycles += n == 4 ? 15 : 11;
		if (a & 0x800000)
		{
			uint32_t w = 0, i, b = a & 0x7FFFFC;
			for (i = 0; i < 4; i++)
				w |= (uint32_t)Rom_Data[((b + i) & Rom_Mask) ^ 1] << (8 * i);
			return lane_read(w, a, n);
		}
		a &= 0x7FFFFF & Rom_Mask;
		return n == 4 ? rd32(Rom_Data + a) : n == 2 ? rd16(Rom_Data + a) : Rom_Data[a];
	case 0x05:
		lm.cycles += 7;
		a &= BAT_SIZE - 1;
		return n == 4 ? rd32(bat + a) : n == 2 ? rd16(bat + a) : bat[a];
	case 0x06:
		lm.cycles += 8;
		return lane_read(synth_read(a), a, n);
	case 0x08:
		lm.cycles += 20;
		a &= XRAM_SIZE - 1;
		return n == 4 ? rd32(xram + a) : n == 2 ? rd16(xram + a) : xram[a];
	case 0x09:
		lm.cycles += 24;
		a &= CRAM_SIZE - 1;
		return n == 4 ? rd32(cram + a) : n == 2 ? rd16(cram + a) : cram[a];
	case 0x0A:
		lm.cycles += 7;
		return lane_read(xlink_read(a), a, n);
	case 0x0B:
		lm.cycles += 7;
		return lane_read(regs_read(a), a, n);
	case 0xFF:
		lm.cycles += 8;
		if (a >= 0xFFFFFF80u)
		{
			uint32_t w = 0;
			switch (a & 0x7C)
			{
			case 0x00:	/* GPIO input: the option word */
			{
				w = console_model() << 8;	/* bits 10:8 the model, bit 6 (unknown console) 0 */
				break;
			}
			case 0x04: w = lm.gpio_out; break;
			case 0x60: w = CLK_HZ; break;
			case 0x64: w = IFACE_ID; break;
			case 0x74: w = 0x80000000u; break;
			}
			return lane_read(w, a, n);
		}
		if (a >= 0xFFFF0000u)
		{
			bus_fault = 1;	/* removed units: no ack */
			return 0;
		}
		return n == 4 ? 0xFFFFFFFF : n == 2 ? 0xFFFF : 0xFF;
	default:
		lm.cycles += 6;
		return n == 4 ? 0xFFFFFFFF : n == 2 ? 0xFFFF : 0xFF;
	}
}

static void bus_write(uint32_t a, uint32_t v, int n)
{
	uint32_t r = a >> 24, d = bus_data(v, n), lanes = lanes_of(a, n);
	switch (r)
	{
	case 0x00:
		lm.cycles += 5;	/* IROM: read-only */
		return;
	case 0x80:
		lm.cycles += 5;
		if (wram_locked(a))
			return;
		a &= 0xFFFF;
		if (n == 4) wr32(wram + a, v); else if (n == 2) wr16(wram + a, (uint16_t)v); else wram[a] = (uint8_t)v;
		return;
	case 0x01:
		lm.cycles += 7;
		fpgio_write(a, d, lanes);
		return;
	case 0x02:
		lm.cycles += 7;
		if (a & 0x800000)
			return;
		a &= 0x1FFF;
		if (n == 4) wr32(ramdp + a, v); else if (n == 2) wr16(ramdp + a, (uint16_t)v); else ramdp[a] = (uint8_t)v;
		return;
	case 0x03:
		lm.cycles += n == 4 ? 15 : 11;
		a &= WS_SIZE - 1;
		if (n == 4) wr32(ws + a, v); else if (n == 2) wr16(ws + a, (uint16_t)v); else ws[a] = (uint8_t)v;
		return;
	case 0x04:
		lm.cycles += n == 4 ? 15 : 11;
		if (a & 0x800000)
			return;
		a &= 0x7FFFFF & Rom_Mask;
		if (n == 4) wr32(Rom_Data + a, v); else if (n == 2) wr16(Rom_Data + a, (uint16_t)v); else Rom_Data[a] = (uint8_t)v;
		return;
	case 0x05:
		lm.cycles += 7;
		a &= BAT_SIZE - 1;
		if (n == 4) wr32(bat + a, v); else if (n == 2) wr16(bat + a, (uint16_t)v); else bat[a] = (uint8_t)v;
		return;
	case 0x06:
		lm.cycles += 8;
		synth_write(a, d, lanes);
		return;
	case 0x08:
		lm.cycles += n == 4 ? 15 : 8;
		a &= XRAM_SIZE - 1;
		if ((lm.xcfg & 0x10000) && a < 0x10000)
			return;
		if (n == 4) wr32(xram + a, v); else if (n == 2) wr16(xram + a, (uint16_t)v); else xram[a] = (uint8_t)v;
		return;
	case 0x09:
		lm.cycles += 24;
		a &= CRAM_SIZE - 1;
		if (n == 4) wr32(cram + a, v); else if (n == 2) wr16(cram + a, (uint16_t)v); else cram[a] = (uint8_t)v;
		return;
	case 0x0A:
		lm.cycles += 7;
		xlink_write(a, d, lanes);
		return;
	case 0x0B:
		lm.cycles += 7;
		regs_write(a, d, lanes);
		return;
	case 0xFF:
		lm.cycles += 8;
		if (a >= 0xFFFFFF80u)
		{
			if ((a & 0x7C) == 0x04)
				lm.gpio_out = merge_lanes(lm.gpio_out, d, lanes);
			return;
		}
		if (a >= 0xFFFF0000u)
			bus_fault = 1;
		return;
	default:
		lm.cycles += 6;
		return;
	}
}

/* ======================= the MCU: RV32IM + Zicsr ======================= */

enum { EXC_IALIGN = 0, EXC_IACCESS = 1, EXC_ILLEGAL = 2, EXC_BREAK = 3, EXC_LALIGN = 4, EXC_LACCESS = 5,
	EXC_SALIGN = 6, EXC_SACCESS = 7, EXC_ECALL = 11 };

static void trap(uint32_t cause, uint32_t epc, uint32_t tval)
{
	lm.mepc = epc;
	lm.mcause = cause;
	lm.mtval = tval;
	lm.mstatus = (lm.mstatus & ~0x88u) | ((lm.mstatus & 8) << 4);	/* MPIE = MIE, MIE = 0 */
	lm.pc = lm.mtvec & ~3u;
	lm.cycles += 13;
}

static uint32_t csr_read(uint32_t c, int *ok)
{
	uint64_t mc = lm.cycles - lm.mcycle_base;
	*ok = 1;
	switch (c)
	{
	case 0x300: return (lm.mstatus & 0x88) | 0x1800;
	case 0x301: return 0x40001100;	/* RV32 I M */
	case 0x304: return lm.mie;
	case 0x305: return lm.mtvec;
	case 0x306: return lm.mcounteren;
	case 0x320: return lm.mcountinhibit;
	case 0x340: return lm.mscratch;
	case 0x341: return lm.mepc;
	case 0x342: return lm.mcause;
	case 0x343: return lm.mtval;
	case 0x344: return lm.irq_buf;
	case 0xB00: case 0xC00: return (uint32_t)mc;
	case 0xB80: case 0xC80: return (uint32_t)(mc >> 32);
	case 0xB02: case 0xC02: return (uint32_t)lm.instret;
	case 0xB82: case 0xC82: return (uint32_t)(lm.instret >> 32);
	case 0xC01: case 0xC81: return 0;	/* time: MTIME is gone */
	case 0xF11: return 0;
	case 0xF12: return 0x13;
	case 0xF13: return 0x01040801;
	case 0xF14: return 0;
	case 0xFC0: return 0x1;
	default:
		if (c >= 0x3A0 && c <= 0x3EF)
			return 0;	/* PMP: none */
		return 0;
	}
}

static void csr_write(uint32_t c, uint32_t v)
{
	uint64_t mc;
	switch (c)
	{
	case 0x300: lm.mstatus = v & 0x88; break;
	case 0x304: lm.mie = v & (MIP_MSI | MIP_MTI | MIP_MEI | 0xF0000u); lm.irq_buf &= lm.mie; break;
	case 0x305: lm.mtvec = v & ~3u; break;
	case 0x306: lm.mcounteren = v; break;
	case 0x320: lm.mcountinhibit = v; break;
	case 0x340: lm.mscratch = v; break;
	case 0x341: lm.mepc = v & ~3u; break;
	case 0x342: lm.mcause = v; break;
	case 0x343: lm.mtval = v; break;
	case 0xB00:
		mc = lm.cycles - lm.mcycle_base;
		mc = (mc & 0xFFFFFFFF00000000ull) | v;
		lm.mcycle_base = lm.cycles - mc;
		break;
	case 0xB80:
		mc = lm.cycles - lm.mcycle_base;
		mc = (mc & 0xFFFFFFFFull) | ((uint64_t)v << 32);
		lm.mcycle_base = lm.cycles - mc;
		break;
	case 0xB02: lm.instret = (lm.instret & 0xFFFFFFFF00000000ull) | v; break;
	case 0xB82: lm.instret = (lm.instret & 0xFFFFFFFFull) | ((uint64_t)v << 32); break;
	default: break;
	}
}

static inline int32_t imm_i(uint32_t i) { return (int32_t)i >> 20; }
static inline int32_t imm_s(uint32_t i) { return ((int32_t)(i & 0xFE000000) >> 20) | ((i >> 7) & 0x1F); }
static inline int32_t imm_b(uint32_t i)
{
	return ((int32_t)(i & 0x80000000) >> 19) | ((i & 0x80) << 4) | ((i >> 20) & 0x7E0) | ((i >> 7) & 0x1E);
}
static inline int32_t imm_j(uint32_t i)
{
	return ((int32_t)(i & 0x80000000) >> 11) | (i & 0xFF000) | ((i >> 9) & 0x800) | ((i >> 20) & 0x7FE);
}

static uint32_t unknown_pc_logged;

/* one instruction (or the entry into an interrupt) */
static void rv_step(void)
{
	uint32_t pc = lm.pc, ins, op, rd, rs1, rs2, f3, a, v, *x = lm.x;
	uint32_t pend;

	/* interrupts: NEORV32 1.4.8.1 latches a level while its mie bit is set (irq_buf) */
	if (lm.cycles >= timer_fire)
		update_lines();
	pend = irq_lines & lm.mie;
	if (pend | lm.irq_buf)
	{
		lm.irq_buf = (lm.irq_buf | pend) & lm.mie;
		if ((lm.mstatus & 8) && lm.irq_buf)
		{
			uint32_t bit, cause;
			if (lm.irq_buf & MIP_MEI) bit = MIP_MEI, cause = 0x8000000Bu;
			else if (lm.irq_buf & MIP_MTI) bit = MIP_MTI, cause = 0x80000007u;
			else bit = MIP_MSI, cause = 0x80000003u;
			lm.irq_buf &= ~bit;
			trap(cause, pc, 0);
			return;
		}
	}

	/* fetch */
	switch (pc >> 24)
	{
	case 0x00:
		ins = rd32(irom + (pc & 0x1FFFC));
		break;
	case 0x80:
		ins = rd32(wram + (pc & 0xFFFC));
		break;
	case 0x08:
		ins = rd32(xram + (pc & (XRAM_SIZE - 4)));
		lm.cycles += 15;	/* run in place from the SRAM: ~8.5 x slower */
		break;
	default:
		trap(EXC_IACCESS, pc, pc);
		return;
	}
	lm.instret++;
	op = ins & 0x7F;
	rd = (ins >> 7) & 31;
	f3 = (ins >> 12) & 7;
	rs1 = (ins >> 15) & 31;
	rs2 = (ins >> 20) & 31;
	lm.pc = pc + 4;

	switch (op)
	{
	case 0x37:	/* lui */
		if (rd) x[rd] = ins & 0xFFFFF000;
		lm.cycles += 2;
		break;
	case 0x17:	/* auipc */
		if (rd) x[rd] = pc + (ins & 0xFFFFF000);
		lm.cycles += 2;
		break;
	case 0x6F:	/* jal */
		a = pc + imm_j(ins);
		if (a & 3) { lm.pc = pc; trap(EXC_IALIGN, pc, a); return; }
		if (rd) x[rd] = pc + 4;
		lm.pc = a;
		lm.cycles += 6;
		break;
	case 0x67:	/* jalr */
		a = (x[rs1] + imm_i(ins)) & ~1u;
		if (a & 3) { lm.pc = pc; trap(EXC_IALIGN, pc, a); return; }
		if (rd) x[rd] = pc + 4;
		lm.pc = a;
		lm.cycles += 8;
		break;
	case 0x63:	/* branches */
	{
		uint32_t s1 = x[rs1], s2 = x[rs2];
		int t;
		switch (f3)
		{
		case 0: t = s1 == s2; break;
		case 1: t = s1 != s2; break;
		case 4: t = (int32_t)s1 < (int32_t)s2; break;
		case 5: t = (int32_t)s1 >= (int32_t)s2; break;
		case 6: t = s1 < s2; break;
		case 7: t = s1 >= s2; break;
		default: lm.pc = pc; trap(EXC_ILLEGAL, pc, ins); return;
		}
		if (t)
		{
			a = pc + imm_b(ins);
			if (a & 3) { lm.pc = pc; trap(EXC_IALIGN, pc, a); return; }
			lm.pc = a;
			lm.cycles += 6;
		}
		else
			lm.cycles += 3;
		break;
	}
	case 0x03:	/* loads */
	{
		int n = (f3 & 3) == 0 ? 1 : (f3 & 3) == 1 ? 2 : 4;
		if ((f3 & 3) == 3 || f3 == 6 || f3 == 7) { lm.pc = pc; trap(EXC_ILLEGAL, pc, ins); return; }
		a = x[rs1] + imm_i(ins);
		if (a & (n - 1)) { lm.pc = pc; trap(EXC_LALIGN, pc, a); return; }
		bus_fault = 0;
		v = bus_read(a, n);
		if (bus_fault) { lm.pc = pc; trap(EXC_LACCESS, pc, a); return; }
		if (f3 == 0) v = (uint32_t)(int32_t)(int8_t)v;
		else if (f3 == 1) v = (uint32_t)(int32_t)(int16_t)v;
		if (rd) x[rd] = v;
		break;
	}
	case 0x23:	/* stores */
	{
		int n = f3 == 0 ? 1 : f3 == 1 ? 2 : 4;
		if (f3 > 2) { lm.pc = pc; trap(EXC_ILLEGAL, pc, ins); return; }
		a = x[rs1] + imm_s(ins);
		if (a & (n - 1)) { lm.pc = pc; trap(EXC_SALIGN, pc, a); return; }
		bus_fault = 0;
		bus_write(a, x[rs2], n);
		if (bus_fault) { lm.pc = pc; trap(EXC_SACCESS, pc, a); return; }
		break;
	}
	case 0x13:	/* register-immediate */
	{
		uint32_t s1 = x[rs1];
		int32_t im = imm_i(ins);
		switch (f3)
		{
		case 0: v = s1 + im; break;
		case 2: v = (int32_t)s1 < im; break;
		case 3: v = s1 < (uint32_t)im; break;
		case 4: v = s1 ^ im; break;
		case 6: v = s1 | im; break;
		case 7: v = s1 & im; break;
		case 1: v = s1 << (rs2); lm.cycles += 2; break;
		default: /* 5 */
			v = (ins & 0x40000000) ? (uint32_t)((int32_t)s1 >> rs2) : s1 >> rs2;
			lm.cycles += 2;
			break;
		}
		if (rd) x[rd] = v;
		lm.cycles += 2;
		break;
	}
	case 0x33:	/* register-register */
	{
		uint32_t s1 = x[rs1], s2 = x[rs2];
		if ((ins >> 25) == 1)	/* M */
		{
			switch (f3)
			{
			case 0: v = s1 * s2; lm.cycles += 8; break;
			case 1: v = (uint32_t)(((int64_t)(int32_t)s1 * (int64_t)(int32_t)s2) >> 32); lm.cycles += 8; break;
			case 2: v = (uint32_t)(((int64_t)(int32_t)s1 * (int64_t)(uint64_t)s2) >> 32); lm.cycles += 8; break;
			case 3: v = (uint32_t)(((uint64_t)s1 * (uint64_t)s2) >> 32); lm.cycles += 8; break;
			case 4:
				if (!s2) v = 0xFFFFFFFF;
				else if (s1 == 0x80000000u && s2 == 0xFFFFFFFFu) v = s1;
				else v = (uint32_t)((int32_t)s1 / (int32_t)s2);
				lm.cycles += 41;
				break;
			case 5: v = s2 ? s1 / s2 : 0xFFFFFFFF; lm.cycles += 41; break;
			case 6:
				if (!s2) v = s1;
				else if (s1 == 0x80000000u && s2 == 0xFFFFFFFFu) v = 0;
				else v = (uint32_t)((int32_t)s1 % (int32_t)s2);
				lm.cycles += 41;
				break;
			default: v = s2 ? s1 % s2 : s1; lm.cycles += 41; break;
			}
		}
		else
		{
			switch (f3)
			{
			case 0: v = (ins & 0x40000000) ? s1 - s2 : s1 + s2; break;
			case 1: v = s1 << (s2 & 31); lm.cycles += 2; break;
			case 2: v = (int32_t)s1 < (int32_t)s2; break;
			case 3: v = s1 < s2; break;
			case 4: v = s1 ^ s2; break;
			case 5: v = (ins & 0x40000000) ? (uint32_t)((int32_t)s1 >> (s2 & 31)) : s1 >> (s2 & 31); lm.cycles += 2; break;
			case 6: v = s1 | s2; break;
			default: v = s1 & s2; break;
			}
			lm.cycles += 2;
		}
		if (rd) x[rd] = v;
		break;
	}
	case 0x0F:	/* fence, fence.i */
		lm.cycles += 3;
		break;
	case 0x73:	/* system */
	{
		uint32_t c = ins >> 20;
		lm.cycles += 3;
		if (f3 == 0)
		{
			if (ins == 0x00000073) { lm.pc = pc; trap(EXC_ECALL, pc, 0); return; }
			if (ins == 0x00100073) { lm.pc = pc; trap(EXC_BREAK, pc, pc); return; }
			if (ins == 0x30200073)	/* mret */
			{
				lm.mstatus = (lm.mstatus & ~0x88u) | ((lm.mstatus >> 4) & 8) | 0x80;
				lm.pc = lm.mepc;
				lm.cycles += 10;
				break;
			}
			if (ins == 0x10500073)	/* wfi: the firmware never uses it */
				break;
			lm.pc = pc; trap(EXC_ILLEGAL, pc, ins); return;
		}
		else
		{
			int ok;
			uint32_t src = (f3 & 4) ? rs1 : x[rs1], old = csr_read(c, &ok), nv;
			int wr = 1;
			switch (f3 & 3)
			{
			case 1: nv = src; break;
			case 2: nv = old | src; wr = rs1 != 0; break;
			default: nv = old & ~src; wr = rs1 != 0; break;
			}
			if (wr)
				csr_write(c, nv);
			if (rd) x[rd] = old;
		}
		break;
	}
	default:
		lm.pc = pc;
		trap(EXC_ILLEGAL, pc, ins);
		if (unknown_pc_logged != pc)
		{
			unknown_pc_logged = pc;
			fprintf(stderr, "paprium_lm: illegal instruction %08X at %08X\n", ins, pc);
		}
		return;
	}
}

static void lm_run_until(uint64_t target)
{
	while (lm.cycles < target)
		rv_step();
}

/* ======================= time ======================= */

/* console master clock cycles -> MCU cycles (PAL: the firmware keeps its NTSC clock) */
static inline uint64_t mclk_to_mcu(uint64_t mclk)
{
	return CPU_Mode ? mclk * CLK_HZ / 53203424u : mclk;
}

static inline uint32_t m68k_now(void)
{
	uint32_t odo = main68k_readOdometer();
	return M68K_Speed == 100 ? odo : (uint32_t)((uint64_t)odo * 100 / M68K_Speed);
}

static inline uint64_t lm_now(void)
{
	uint32_t c = m68k_now();
	return lm.fb + (c > lm.fo ? mclk_to_mcu((uint64_t)(c - lm.fo) * 7) : 0);
}

static inline void lm_sync(void)
{
	uint64_t t = lm_now();
	if (lm.cycles < t)
		lm_run_until(t);
}

/* ======================= the console side ======================= */

static void post(int b, unsigned d)
{
	lm.arr = (lm.arr + 1) & 0xFFFF;
	if (b)
	{
		lm.r_ea = d & 0xFFFF;
		lm.cause |= 1;
		lm.stamp_b = timer_now();
		lm.seqlat = (lm.seqlat & 0xFFFF0000u) | lm.arr;
		if ((d >> 8) == 0xDA || (d >> 8) == 0xDB || (d >> 8) == 0xF2)
			lm.guard = 1;
	}
	else
	{
		lm.r_ec = d & 0xFFFF;
		lm.cause |= 2;
		lm.stamp_a = timer_now();
		lm.seqlat = (lm.seqlat & 0xFFFFu) | (lm.arr << 16);
	}
	update_lines();
}

static unsigned page_read(uint32_t a)
{
	switch (a & 0x1E)
	{
	case 0x04:
	{
		uint32_t busy = lm.guard | !lm.stream_valid;
		return console_model() << 8 | busy << 2;	/* bit 6, "unknown console", stays 0 */
	}
	case 0x06: return lm.r_e6;
	case 0x0A: return lm.r_ea;
	case 0x0C: return lm.r_ec;
	default: return 0;
	}
}

static unsigned window_pop(void)
{
	unsigned v = rd16(ws + (lm.sptr & (WS_SIZE - 2)));
	lm.sptr = (lm.sptr + 2) & (WS_SIZE - 1);
	if (lm.remaining)
	{
		if (lm.remaining == 1)
			lm.stream_valid = 0;
		lm.remaining--;
	}
	return v;
}

static unsigned read_word68(uint32_t a)
{
	a &= 0xFFFFFE;
	if (a < 0x2000)
	{
		lm_sync();
		return a >= 0x1FE0 ? page_read(a) : rd16(ramdp + a);
	}
	if (a < 0x8000)
		return rom_word(a) ^ (lm.mini_view ? 0 : 0xA8A2);
	if (a >= 0xC000 && a < 0x10000)
	{
		lm_sync();
		if (lm.window_en && !lm.mini_view)
			return window_pop();
	}
	return rom_word(a);
}

static unsigned int lm_rb(unsigned int a)
{
	unsigned w;
	a &= 0xFFFFFF;
	if (a >= 0x10000 || (a >= 0x2000 && a < 0xC000 && a >= 0x8000))
		return rom_byte68(a);
	w = read_word68(a);
	return (a & 1) ? (w & 0xFF) : (w >> 8);
}

static unsigned int lm_rw(unsigned int a)
{
	a &= 0xFFFFFF;
	if (a >= 0x10000)
		return rom_word(a);
	return read_word68(a);
}

static void write_word68(uint32_t a, unsigned d)
{
	if (a >= 0x2000)
		return;
	lm_sync();
	if (a >= 0x1FE0)
	{
		if ((a & 0x1E) == 0x0A)
			post(1, d);
		else if ((a & 0x1E) == 0x0C)
			post(0, d);
		return;
	}
	wr16(ramdp + (a & 0x1FFE), (uint16_t)d);
}

static void lm_wb(unsigned int a, unsigned int d)
{
	a &= 0xFFFFFF;
	d &= 0xFF;
	write_word68(a & ~1u, d | (d << 8));	/* the 68000 drives the byte on both halves: the whole word */
}

static void lm_ww(unsigned int a, unsigned int d)
{
	write_word68(a & 0xFFFFFE, d & 0xFFFF);
}

/* ======================= the firmware file ======================= */

static uint32_t crc32_ieee(const uint8_t *p, size_t n)
{
	static uint32_t t[256];
	uint32_t c;
	size_t i;
	if (!t[1])
		for (i = 0; i < 256; i++)
		{
			int k;
			c = (uint32_t)i;
			for (k = 0; k < 8; k++)
				c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			t[i] = c;
		}
	c = 0xFFFFFFFFu;
	for (i = 0; i < n; i++)
		c = t[(c ^ p[i]) & 0xFF] ^ (c >> 8);
	return c ^ 0xFFFFFFFFu;
}

/* the file (on disk every 16-bit pair swapped: MCU byte j = file byte j ^ 1): 0 = good */
static int fw_load(const char *path, char *why, size_t whylen)
{
	FILE *f;
	static uint8_t raw[0x40000], m[0x40000];
	size_t len;
	uint32_t i, hdr[0x20];
	if (!strcmp(fw_loaded_path, path))
		return 0;
	f = fopen(path, "rb");
	if (!f)
	{
		snprintf(why, whylen, "cannot open %s", path);
		return 1;
	}
	len = fread(raw, 1, sizeof(raw), f);
	i = fgetc(f) != EOF;
	fclose(f);
	if (len != sizeof(raw) || i)
	{
		snprintf(why, whylen, "not 256 KB");
		return 1;
	}
	for (i = 0; i < sizeof(raw); i++)
		m[i] = raw[i ^ 1];
	for (i = 0; i < 0x20; i++)
		hdr[i] = rd32(m + 4 * i);
	if (hdr[0] != 0x52464146u || hdr[1] != 0x00800001u || hdr[2] != 0x40000)
	{
		snprintf(why, whylen, "not a Little-Man Firmware file");
		return 1;
	}
	if (crc32_ieee(m, 0x7C) != hdr[0x1F] || crc32_ieee(m + 0x80, 0x40000 - 0x80) != hdr[0x0B])
	{
		snprintf(why, whylen, "the file is damaged (CRC)");
		return 1;
	}
	if (hdr[5] != IFACE_ID || hdr[6] != FEAT_WORD || hdr[7] != CLK_HZ || hdr[3] != 0x00583001u)
	{
		snprintf(why, whylen, "made for another core version (interface %08X)", hdr[5]);
		return 1;
	}
	if (hdr[0x0C] != 0 || hdr[0x0D] != IROM_SIZE || hdr[0x0F] != 0x80002C00u || hdr[0x10] != 0x8000 ||
		hdr[0x12] != 0x08000000u || hdr[0x13] > 0x10000 || (hdr[0x13] & 3) ||
		hdr[0x0E] + IROM_SIZE > 0x40000 || hdr[0x11] + 0x8000 > 0x40000 || hdr[0x14] + hdr[0x13] > 0x40000)
	{
		snprintf(why, whylen, "unexpected layout");
		return 1;
	}
	memcpy(fw_irom, m + hdr[0x0E], IROM_SIZE);
	memcpy(fw_wram, m + hdr[0x11], 0x8000);
	fw_sram_len = hdr[0x13];
	memset(fw_sram, 0, sizeof(fw_sram));
	memcpy(fw_sram, m + hdr[0x14], fw_sram_len);
	snprintf(fw_loaded_path, sizeof(fw_loaded_path), "%s", path);
	{
		char msg[160];
		snprintf(msg, sizeof(msg), "Paprium: Little-Man Firmware %u.%u", hdr[8] >> 24, (hdr[8] >> 16) & 0xFF);
		Core_Info(msg);
	}
	return 0;
}

/* ======================= the sound bank cache ======================= */

static char bank_dir[1024];	/* beside the firmware (the ROM's folder when it came from the ROM's archive) */
static void bank_image_path(char *p, size_t n)
{
	snprintf(p, n, "%spaprium_sound.cache", bank_dir);
}

static void bank_image_load_file(void)
{
	char p[1100];
	FILE *f;
	if (bank_image_ok)
		return;
	bank_image_path(p, sizeof(p));
	f = fopen(p, "rb");
	if (!f)
		return;
	if (fread(bank_image, 1, BANK_IMAGE, f) == BANK_IMAGE && rd32(bank_image) == 0x52504150u &&
		rd32(bank_image + 4) == 0x31444E53u)
		bank_image_ok = 1;
	fclose(f);
}

/* the firmware set CACHE: the image in CRAM is complete and checked */
static void bank_image_save(void)
{
	char p[1100];
	FILE *f;
	if (bank_image_ok && !memcmp(bank_image, cram, BANK_IMAGE))
		return;
	memcpy(bank_image, cram, BANK_IMAGE);
	bank_image_ok = 1;
	bank_image_path(p, sizeof(p));
	f = fopen(p, "wb");
	if (!f)
		return;
	fwrite(bank_image, 1, BANK_IMAGE, f);
	fclose(f);
}

/* ======================= reset, power-on ======================= */

/* the cart's reset (power-on, Soft Reset): the MCU and the FPGA registers; the memories stay */
static void lm_sys_reset(void)
{
	memset(lm.x, 0, sizeof(lm.x));
	lm.pc = 0;
	lm.mstatus = lm.mie = lm.mtvec = lm.mscratch = lm.mepc = lm.mcause = lm.mtval = lm.irq_buf = 0;
	lm.mcounteren = lm.mcountinhibit = lm.gpio_out = 0;
	lm.mcycle_base = lm.cycles;
	lm.instret = 0;
	lm.timer_base = lm.cycles;
	lm.ctrl = 0x09;
	lm.cause = lm.msip = lm.tcmp = lm.ten = lm.stamp_a = lm.stamp_b = lm.wlock = lm.vscnt = 0;
	lm.r_e4 = lm.r_e6 = lm.r_ea = lm.r_ec = lm.guard = lm.stream_valid = lm.window_en = lm.mini_view = 0;
	lm.remaining = lm.sptr = 0;
	memset(lm.dec_q, 0, sizeof(lm.dec_q));
	lm.dec_depth = lm.dec_hi = lm.dec_base = lm.dec_stat = lm.dec_words = 0;
	lm.bar = 0;
	memset(lm.xlink_misc, 0, sizeof(lm.xlink_misc));
	synth_reset();
	lm.released = 0;
	update_lines();
}

/* the battery: blank (all 0, as Gens clears SRAM) -> the EEPROM's 0xFF; the high-level code's saves (slots 1-4 as
   0x780-byte banks at the start of SRAM) go into a blank battery as the plain layout the firmware imports once at its
   boot (slot 4's first 0x200 bytes at 0x000, slots 1-3's first 0x100 bytes at 0x400, 0x600, 0x800) */
static void battery_prepare(void)
{
	int i, used = 0, old = 0;
	for (i = 0; i < BAT_SIZE; i++)
		if (bat[i] != 0x00 && bat[i] != 0xFF)
			used = 1;
	if (used)
		return;
	for (i = 0; i < 4 * 0x780; i++)
		if (SRAM[i] != 0x00 && SRAM[i] != 0xFF)
			old = 1;
	memset(bat, 0xFF, BAT_SIZE);
	if (!old)
		return;
	memcpy(bat + 0x000, SRAM + 3 * 0x780, 0x200);
	for (i = 1; i <= 3; i++)
		memcpy(bat + 0x200 + 0x200 * i, SRAM + (i - 1) * 0x780, 0x100);
	Core_Info("Paprium: the saves of the built-in emulation were taken over");
}

/* the MCU alone until it releases the 68000 (CTRL.HOLD = 0), or until CACHE is set (stop_at_cache) */
static int lm_boot(int stop_at_cache)
{
	uint64_t limit = lm.cycles + (uint64_t)CLK_HZ * 120;
	while (lm.cycles < limit)
	{
		lm_run_until(lm.cycles + 100000);
		if (stop_at_cache && (lm.cache & 0x80000000u))
			return 0;
		if (!(lm.ctrl & 1))
			return 0;
	}
	return 1;
}

static void lm_memories_power_on(void)
{
	memset(irom, 0, sizeof(irom));
	memcpy(irom, fw_irom, IROM_SIZE);
	memset(wram, 0, sizeof(wram));
	memcpy(wram + 0x2C00, fw_wram, 0x8000);
	memset(ramdp, 0, sizeof(ramdp));
	memset(ws, 0, WS_SIZE);
	memset(xram, 0, XRAM_SIZE);
	memcpy(xram, fw_sram, fw_sram_len);
	memset(cram, 0, CRAM_SIZE);
	memset(lm.dec_ring, 0, sizeof(lm.dec_ring));
	lm.xcfg = lm.cache = lm.cache_loaded = 0;
}

/* power-on: 1 = the firmware runs this session */
int Paprium_Find_Firmware(char *path, char *cache_dir, int n);	/* Rom.cpp */
void Core_Release_Temp_Files(const char *category, const char *exceptName);

static int lm_power_on(void)
{
	char why[200];
	int bad;
	if (!ws)
	{
		ws = (uint8_t *)calloc(1, WS_SIZE);
		xram = (uint8_t *)calloc(1, XRAM_SIZE);
		cram = (uint8_t *)calloc(1, CRAM_SIZE);
		bank_image = (uint8_t *)calloc(1, BANK_IMAGE);
		if (!ws || !xram || !cram || !bank_image)
			return 0;
	}
	{
		char path[1024], dir[1024];
		int found = Paprium_Find_Firmware(path, dir, sizeof(path));
		if (!found && getenv("GENS64_PAPRIUM_FIRMWARE"))	/* for tests (gens-movietest has no BIOS dialog) */
		{
			char *e;
			snprintf(path, sizeof(path), "%s", getenv("GENS64_PAPRIUM_FIRMWARE"));
			snprintf(dir, sizeof(dir), "%s", path);
			e = strrchr(dir, '/');
			*(e ? e + 1 : dir) = 0;
			found = 1;
		}
		if (!found)
			return 0;	/* none: the built-in emulation, nothing to say */
		if (strcmp(bank_dir, dir))
			bank_image_ok = 0;
		snprintf(bank_dir, sizeof(bank_dir), "%s", dir);
		bad = fw_load(path, why, sizeof(why));
		if (found == 2)
		{
			fw_loaded_path[0] = 0;	/* a temporary file: read again next time */
			Core_Release_Temp_Files("paprium", NULL);
		}
	}
	if (bad)
	{
		char msg[300];
		if (!why[0])
			return 0;
		snprintf(msg, sizeof(msg), "Paprium: Little-Man Firmware not used (%s): built-in emulation", why);
		Core_Info(msg);
		return 0;
	}
	memset(&lm, 0, sizeof(lm));
	memcpy(lm.magic, "PAPRLM1", 8);
	battery_prepare();

	/* the sound bank: unpacked by the firmware at its first boot (seconds); then always the same boot, from the
	   image, so that every session (a movie, both ends of netplay) starts alike */
	bank_image_load_file();
	if (!bank_image_ok)
	{
		uint8_t *keep = (uint8_t *)malloc(BAT_SIZE);
		if (keep)
			memcpy(keep, bat, BAT_SIZE);
		Core_Info("Paprium: unpacking the sound bank (first start)...");
		lm_memories_power_on();
		lm_sys_reset();
		lm_boot(1);
		if (keep)
		{
			memcpy(bat, keep, BAT_SIZE);
			free(keep);
		}
		if (!bank_image_ok)
			Core_Info("Paprium: the sound bank was not unpacked");
		memset(&lm, 0, sizeof(lm));
		memcpy(lm.magic, "PAPRLM1", 8);
	}
	lm_memories_power_on();
	if (bank_image_ok)
	{
		memcpy(cram, bank_image, BANK_IMAGE);
		lm.cache_loaded = BANK_IMAGE;
	}
	return 1;
}

/* ======================= the interface for paprium.c ======================= */

int LM_Active(void)
{
	return lm_on;
}

void LM_Detect(void)
{
	lm_power_pending = 1;
	lm_on = 0;
}

void LM_Power_Next(void)
{
	lm_power_pending = 1;
}

/* every reset; returns 1 when the firmware runs */
int LM_Reset(void)
{
	if (lm_power_pending)
	{
		lm_power_pending = 0;
		lm_on = Paprium_Use_Firmware ? lm_power_on() : 0;
	}
	if (!lm_on)
		return 0;
	lm_sys_reset();
	if (lm_boot(0))
		Core_Info("Paprium: the firmware never released the console");
	if (getenv("GENS64_PAPRIUM_LM_DEBUG"))
		lm_dbg("LM boot: released=%d cycles=%llu pc=%08X ctrl=%02X cache=%08X loaded=%X\n", !(lm.ctrl & 1),
			(unsigned long long)lm.cycles, lm.pc, lm.ctrl, lm.cache, lm.cache_loaded);
	lm.released = 1;
	lm.fb = lm.cycles;
	lm.fo = m68k_now();
	return 1;
}

void LM_Install(void **rb, void **rw, void **wb, void **ww)
{
	int i;
	for (i = 0; i < 20; i++)
	{
		rb[i] = (void *)lm_rb;
		rw[i] = (void *)lm_rw;
	}
	wb[0] = (void *)lm_wb;
	ww[0] = (void *)lm_ww;
}

int LM_Fetch(struct STARSCREAM_PROGRAMREGION *f)
{
	f[0].lowaddr = 0x000000;
	f[0].highaddr = 0x001FFF;
	f[0].offset = GA(ramdp);
	f[1].lowaddr = 0x002000;
	f[1].highaddr = 0x7FFFFF;
	f[1].offset = GA(Rom_Data);
	f[2].lowaddr = 0x800000;	/* mirror */
	f[2].highaddr = 0x9FFFFF;
	f[2].offset = GA(Rom_Data) - 0x800000;
	return 3;
}

unsigned int LM_DMA_Word(unsigned int a)
{
	return lm_rw(a & 0xFFFFFE);
}

/* the end of a frame: the MCU to the frame's end, VSCNT counts the frame's vertical sync */
void LM_Frame(void)
{
	uint32_t total = (uint32_t)VDP_Num_Lines * 488;
	uint64_t t_vs = lm.fb + mclk_to_mcu((uint64_t)((uint32_t)(VDP_Num_Vis_Lines + 11) * 3420 > lm.fo * 7 ?
		(uint32_t)(VDP_Num_Vis_Lines + 11) * 3420 - lm.fo * 7 : 0));
	uint64_t t_end = lm.fb + mclk_to_mcu((uint64_t)(total > lm.fo ? total - lm.fo : 0) * 7);
	uint64_t now = lm_now();
	if (t_end < now)
		t_end = now;
	if (lm.cycles < t_vs)
		lm_run_until(t_vs);
	lm.vscnt = (lm.vscnt + 1) & 0xFFFF;
	lm_run_until(t_end);
	lm.fb = t_end;
	lm.fo = 0;
	if (getenv("GENS64_PAPRIUM_LM_DEBUG") && lm.vscnt % 60 == 0)
		lm_dbg("LM f%u: pc=%08X e4=%04X e6=%04X ea=%04X ec=%04X win=%d mini=%d valid=%d rem=%u cause=%X mie=%X mst=%X instr=%llu\n",
			lm.vscnt, lm.pc, lm.r_e4, lm.r_e6, lm.r_ea, lm.r_ec, lm.window_en, lm.mini_view, lm.stream_valid, lm.remaining,
			lm.cause, lm.mie, lm.mstatus, (unsigned long long)lm.instret);
}

void LM_Close(void)
{
	lm_on = 0;
}

/* ======================= savestate ======================= */

/* saved: the state, WRAM, RAMDP, the workspace, the SRAM, CRAM past the bank image except the SFX bank (a copy of
   the ROM made at every boot); the battery is in Gens's SRAM (saved with it) */
#define CRAM_SAVE_A	BANK_IMAGE
#define CRAM_SAVE_A_END	0x200000
#define CRAM_SAVE_B	0x290000
#define LM_STATE_BODY	(sizeof(lm_t) + WRAM_SIZE + RAMDP_SIZE + WS_SIZE + XRAM_SIZE + \
			 (CRAM_SAVE_A_END - CRAM_SAVE_A) + (CRAM_SIZE - CRAM_SAVE_B) + BAT_SIZE)

int LM_State_Size(void)
{
	return (int)((16 + LM_STATE_BODY + 0xFFF) & ~0xFFFu);
}

void LM_Save(unsigned char *d)
{
	unsigned char *p = d + 16;
	memset(d, 0, 16);
	memcpy(d, "PALM", 4);
	memcpy(p, &lm, sizeof(lm)); p += sizeof(lm);
	memcpy(p, wram, WRAM_SIZE); p += WRAM_SIZE;
	memcpy(p, ramdp, RAMDP_SIZE); p += RAMDP_SIZE;
	memcpy(p, ws, WS_SIZE); p += WS_SIZE;
	memcpy(p, xram, XRAM_SIZE); p += XRAM_SIZE;
	memcpy(p, cram + CRAM_SAVE_A, CRAM_SAVE_A_END - CRAM_SAVE_A); p += CRAM_SAVE_A_END - CRAM_SAVE_A;
	memcpy(p, cram + CRAM_SAVE_B, CRAM_SIZE - CRAM_SAVE_B); p += CRAM_SIZE - CRAM_SAVE_B;
	memcpy(p, bat, BAT_SIZE);
}

void LM_Load(const unsigned char *d)
{
	const unsigned char *p = d + 16;
	if (memcmp(d, "PALM", 4) || memcmp(((const lm_t *)p)->magic, "PAPRLM1", 8))
		return;
	memcpy(&lm, p, sizeof(lm)); p += sizeof(lm);
	memcpy(wram, p, WRAM_SIZE); p += WRAM_SIZE;
	memcpy(ramdp, p, RAMDP_SIZE); p += RAMDP_SIZE;
	memcpy(ws, p, WS_SIZE); p += WS_SIZE;
	memcpy(xram, p, XRAM_SIZE); p += XRAM_SIZE;
	memcpy(cram + CRAM_SAVE_A, p, CRAM_SAVE_A_END - CRAM_SAVE_A); p += CRAM_SAVE_A_END - CRAM_SAVE_A;
	memcpy(cram + CRAM_SAVE_B, p, CRAM_SIZE - CRAM_SAVE_B); p += CRAM_SIZE - CRAM_SAVE_B;
	memcpy(bat, p, BAT_SIZE);
	update_lines();
}
