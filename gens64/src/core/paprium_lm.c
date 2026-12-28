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
#include <stddef.h>

#include "gens64_addr.h"
#include "Star_68k.h"
#include "paprium.h"
#include "paprium_lm.h"
#include "Mem_Z80.h"	/* Z80_68K_Bus_Wait */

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

/* the synth's own state (the scheduler, the DT DMA, the queue of TIM6 instants, the stand-in) */
typedef struct syn_t
{
	uint32_t config, flags, wmaster, wboost, smaster, smcfg, echob, echos, dtout, timeout;
	int32_t ymf_a, ymf_b;
	uint32_t path, half, nblk, blk, fp, cur, fill, cnt;	/* the chip's words (G+0x06 ...) */
	uint32_t dtrun, dt_off, dt_hold, pc;			/* the DT DMA; pc = TIM8 strobes mod 1,920 */
	uint64_t base, n8, n6;					/* the timebase: reset cycle, next TIM8 / TIM6 */
	uint32_t stamp[32], st_n;				/* the strobe count at the last 32 arrivals */
	struct { uint64_t ts; uint32_t pc, need; } q[8];
	uint32_t q_rp, q_n;
	uint32_t slot_ring, slot_v;				/* the chip's stack slot of the boost (B4) */
	int64_t lp[2];						/* the DC blocker */
	uint32_t pad[8];
} syn_t;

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
	uint32_t sy[0x280];	/* [0x100..0x27F]: the voice / SFX windows */
	uint32_t arr, done, seqlat;
	syn_t syn;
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

/* ======================= the synth (0x0600_0000) ======================= */

/* MCU_INTERFACE v1.3 3.10 and the MiSTer RTL (paprium_synth*.sv, blocks B1-B9): the cart chip's per-block and
   per-sample audio work. TIM8 strobes at 48 kHz and TIM6 instants at 479.52 Hz (100.1 strobes) from one accumulator in
   tenths of a sample; each TIM6 instant is queued with NEED = ARR and serviced once DONE has reached it (or after
   TIMEOUT); a serviced instant takes the chip's block decision and, if it mixes, the block runs at once, whole
   (envelope, BGM echo prefill, 16 wave voices, BGM ring write, SFX prefill, 8 SFX channels, SFX ring write, the output
   stage into dac_buf). In DT mode every strobe plays dac_buf through the DTOUT stand-in; in YM mode the firmware's
   Z80 packet takes dac_buf_L to the console's YM2612 DAC. */

#define CR_BANK		0x000100
#define CR_BGMRING	0x152100
#define CR_SFXRING	0x15C100
#define CR_DACBUF_L	0x170000
#define CR_DACBUF_R	0x170F00
#define CR_CURVE_CTR	0x198000

static uint16_t level_T[512];
static const int16_t sfx8_tab[256] = {
	-845, -819, -794, -770, -745, -722, -700, -678, -657, -636, -617, -598, -579, -561, -544, -526,
	-510, -495, -479, -464, -449, -435, -422, -409, -396, -383, -371, -359, -348, -337, -326, -316,
	-306, -297, -288, -278, -269, -260, -253, -245, -236, -229, -222, -214, -207, -201, -194, -188,
	-182, -176, -170, -165, -159, -154, -149, -144, -139, -135, -130, -126, -122, -117, -113, -110,
	-106, -102,  -99,  -95,  -92,  -89,  -85,  -82,  -80,  -77,  -73,  -71,  -69,  -66,  -63,  -61,
	 -59,  -57,  -55,  -52,  -50,  -48,  -46,  -45,  -42,  -40,  -39,  -37,  -36,  -34,  -33,  -31,
	 -29,  -28,  -27,  -25,  -24,  -23,  -22,  -20,  -19,  -18,  -17,  -16,  -15,  -14,  -13,  -12,
	 -11,  -11,   -9,   -8,   -7,   -6,   -6,   -5,   -4,   -4,   -3,   -2,   -2,   -1,   -1,    0,
	   0,    1,    1,    2,    2,    3,    4,    4,    5,    6,    6,    7,    8,    9,   11,   11,
	  12,   13,   14,   15,   16,   17,   18,   19,   20,   22,   23,   24,   25,   27,   28,   29,
	  31,   33,   34,   36,   37,   39,   40,   42,   45,   46,   48,   50,   52,   55,   57,   59,
	  61,   63,   66,   69,   71,   73,   77,   80,   82,   85,   89,   92,   95,   99,  102,  106,
	 110,  113,  117,  122,  126,  130,  135,  139,  144,  149,  154,  159,  165,  170,  176,  182,
	 188,  194,  201,  207,  214,  222,  229,  236,  245,  253,  260,  269,  278,  288,  297,  306,
	 316,  326,  337,  348,  359,  371,  383,  396,  409,  422,  435,  449,  464,  479,  495,  510,
	 526,  544,  561,  579,  598,  617,  636,  657,  678,  700,  722,  745,  770,  794,  819,  845,
};
static const int16_t sfx4_tab[16] = {
	-790, -790, -475, -282, -165,  -92,  -47,  -18,    0,   18,   47,   92,  165,  282,  475,  790,
};

/* the chip's level table (its boot code; the firmware's chip_level_init) */
static void syn_tables_init(void)
{
	uint32_t x = 256u << 23, c, k;
	if (level_T[256])
		return;
	for (k = 255; k >= 2; k--)
	{
		c = (x + ((1u << 23) - 1u)) >> 23;
		level_T[k] = (uint16_t)(c > 255 ? 255 : c);
		x = (uint32_t)(((uint64_t)x * 2114190000u) >> 31);
	}
	level_T[0] = level_T[1] = 0;
	for (k = 0; k < 256; k++)
		level_T[256 + k] = (uint16_t)(255 + k);
}

static inline int16_t cr16s(uint32_t a) { return (int16_t)rd16(cram + (a & (CRAM_SIZE - 2))); }
static inline uint16_t cr16(uint32_t a) { return rd16(cram + (a & (CRAM_SIZE - 2))); }
static inline void cw16(uint32_t a, uint16_t v) { wr16(cram + (a & (CRAM_SIZE - 2)), v); }
static inline int16_t s16(int32_t v) { return (int16_t)(uint16_t)v; }
static inline int32_t div_tz(int32_t a, int32_t b) { return a / b; }	/* C division: toward zero */
static inline uint32_t mul_clamp(uint32_t a, uint32_t b) { uint32_t p = (a * b) >> 8; return p > 0xFFFF ? 0xFFFF : p; }

/* the voice / SFX windows (state RAM) */
#define VW(v, w) lm.sy[0x100 + (v) * 16 + (w)]
#define SW(c, w) lm.sy[0x200 + (c) * 16 + (w)]

/* the global registers */
#define SY lm.syn

static void syn_schedule(void);
static void syn_reset(void)
{
	syn_tables_init();
	memset(&SY, 0, sizeof(SY));
	SY.timeout = CLK_HZ / 200;
	SY.base = lm.cycles;
	SY.n8 = SY.n6 = 1;
	lm.arr = lm.done = lm.seqlat = 0;
	syn_schedule();
}

static inline uint64_t syn_t8(uint64_t n) { return SY.base + (n * CLK_HZ + 47999) / 48000; }
static inline uint64_t syn_t6(uint64_t m) { return SY.base + (m * 1001 * (uint64_t)CLK_HZ + 479999) / 480000; }
static uint64_t syn_next;	/* the next TIM8 / TIM6 event (MCU cycle) */
static void syn_schedule(void)
{
	uint64_t a = syn_t8(SY.n8), b = syn_t6(SY.n6);
	syn_next = a < b ? a : b;
}

static inline uint32_t mod1920(int32_t v) { v %= 1920; return (uint32_t)(v < 0 ? v + 1920 : v); }
static inline uint32_t syn_live_idx(void) { return SY.dtrun ? mod1920((int32_t)SY.pc - (int32_t)SY.dt_off) : SY.dt_hold; }

/* the output of the frame (48 kHz, DT playback) */
#define SYN_OUT_MAX 4096
static int16_t syn_out[2][SYN_OUT_MAX];
static int syn_out_n;

/* ---- B3: the wave envelope of one block ---- */
static void syn_env(void)
{
	int v;
	int playing = (SY.flags >> 1) & 1, seqon = SY.flags & 1;
	for (v = 0; v < 16; v++)
	{
		uint32_t w7 = VW(v, 7), w8 = VW(v, 8), r1 = VW(v, 9), r2 = VW(v, 10);
		int16_t lev = (int16_t)(w7 & 0xFFFF);
		uint16_t cnt = (uint16_t)(w7 >> 16);
		uint32_t st = w8 & 0xFF, nst = st;
		if (!playing)
		{
			if (lev > 7) lev = s16(lev - 8);
			else if (lev) lev = s16(lev - 1);
			VW(v, 7) = (w7 & 0xFFFF0000u) | (uint16_t)lev;
			continue;
		}
		if (!seqon)
			continue;
		{
			uint32_t ar = r1 & 0xFF, hold = (r1 >> 8) & 0xFF, dr = (r1 >> 16) & 0xFF, sl = r1 >> 24;
			uint32_t sus = r2 & 0xFF, d2r = (r2 >> 8) & 0xFF, rr = (r2 >> 16) & 0xFF;
			int32_t t;
			switch (st)
			{
			case 0: lev = 0; break;
			case 1:
				if (ar == 0) lev = 0x5FF;
				else if (ar == 0xFF) { lev = 0x5FF; cnt = 0; nst = 2; }
				else
				{
					t = s16(lev + (int32_t)ar);
					if (t <= 0x5FE) lev = (int16_t)t;
					else { lev = 0x5FF; cnt = 0; nst = 2; }
				}
				break;
			case 2: cnt++; if (cnt >= hold * 6) nst = 3; break;
			case 3:
				lev = s16(lev - (int32_t)dr);
				if (lev <= (int32_t)(sl * 6)) { lev = (int16_t)(sl * 6); cnt = 0; nst = 4; }
				break;
			case 4: cnt++; if (cnt >= sus * 6) nst = 5; break;
			case 5: case 6:
				lev = s16(lev - (int32_t)(st == 5 ? d2r : rr));
				if (lev <= 0) { cnt = 0; lev = 0; nst = 0; }
				break;
			case 7:
				t = s16(div_tz(lev, 2) - 0x20);
				if (t <= 0) { lev = 0; nst = 0; }
				else lev = (int16_t)t;
				break;
			default: break;
			}
			VW(v, 7) = ((uint32_t)cnt << 16) | (uint16_t)lev;
			VW(v, 8) = (w8 & ~0xFFu) | (nst & 0xFF);
		}
	}
}

/* the BGM bus (160 frames) and the SFX bus (80 frames): {L, R} s16 */
static int16_t bus_bgm[160][2], bus_sfx[80][2];

/* ---- B7: the echo phases ---- */
static void syn_echo_prefill(int sfx, int ym)
{
	uint32_t reg = sfx ? SY.echos : SY.echob;
	int on = sfx ? (((SY.flags >> 2) & 1) && !ym && ((SY.flags >> 4) & 1)) : (!ym && ((SY.flags >> 3) & 1));
	int pairs = sfx ? 20 : 40, j, k;
	int16_t (*bus)[2] = sfx ? bus_sfx : bus_bgm;
	if (!on)
	{
		memset(bus, 0, sizeof(int16_t) * 2 * pairs * 4);
		return;
	}
	{
		uint32_t b = ((reg >> 24) - ((reg >> 16) & 0xFF)) & 0xFF;
		int32_t gain = (int16_t)(reg & 0xFFFF);
		uint32_t base = sfx ? CR_SFXRING + 80 * b : CR_BGMRING + 160 * b;
		for (j = 0; j < pairs; j++)
		{
			int16_t l = s16(div_tz(gain * cr16s(base + 4 * j), 256));
			int16_t r = s16(div_tz(gain * cr16s(base + 4 * j + 2), 256));
			for (k = 0; k < 4; k++)
			{
				bus[4 * j + k][0] = l;
				bus[4 * j + k][1] = r;
			}
		}
	}
	if (sfx)
		SY.slot_ring = 1;	/* the SFX prefill leaves the ring's address in the chip's stack slot */
}

static void syn_echo_write(int sfx)
{
	uint32_t *reg = sfx ? &SY.echos : &SY.echob;
	uint32_t idx = (((*reg >> 24) + 1) & 0xFF), base, j;
	int pairs = sfx ? 20 : 40;
	int16_t (*bus)[2] = sfx ? bus_sfx : bus_bgm;
	*reg = (*reg & 0x00FFFFFFu) | (idx << 24);
	base = sfx ? CR_SFXRING + 80 * idx : CR_BGMRING + 160 * idx;
	for (j = 0; j < (uint32_t)pairs; j++)
	{
		cw16(base + 4 * j, (uint16_t)bus[4 * j][0]);
		cw16(base + 4 * j + 2, (uint16_t)bus[4 * j][1]);
	}
}

/* ---- B4 + B5: the 16 wave voices ---- */
static void syn_wave(int ym)
{
	int v, f;
	if ((SY.flags & 3) != 3)
		return;
	for (v = 0; v < 16; v++)
	{
		uint32_t pos = VW(v, 0), len = VW(v, 1), loop = VW(v, 2), base = VW(v, 3) & 0x3FFFFF;
		uint32_t w4 = VW(v, 4), w5 = VW(v, 5), w6 = VW(v, 6), w7 = VW(v, 7), w8 = VW(v, 8);
		uint32_t step = w4 & 0xFFFF, declick = w4 >> 16;
		int16_t level = (int16_t)(w7 & 0xFFFF);
		uint32_t st = w8 & 0xFF, bb = (w8 >> 8) & 0xFF, mute = w8 >> 16;
		int16_t old_l = (int16_t)(w6 & 0xFFFF), old_r = (int16_t)(w6 >> 16);
		uint32_t slot, mL, mR, T, gL, gR, g, endpos;
		int mono, fast, ended = 0, lastl = 0, lastr = 0, any = 0;
		if (!st || !len || !level || mute)
		{
			VW(v, 6) = 0;	/* skipped: LAST_L = LAST_R = 0 */
			continue;
		}
		/* B4: the gains */
		if ((SY.flags >> 5) & 1)
		{
			uint32_t boost = SY.wboost & 0xFFFF;
			SY.slot_ring = 0;
			SY.slot_v = bb ? boost : boost >> 1;
		}
		slot = SY.slot_ring ? 0xC01E5800u : SY.slot_v;
		{
			uint32_t wm = SY.wboost >> 16;	/* WAVEMASTER (G+0x2C) */
			uint32_t t1 = ((SY.wmaster & 0xFFFF) * (slot + 256)) >> 8;
			uint32_t t2 = (wm * t1) >> 8;
			mL = t2 > 0xFFFF ? 0xFFFF : t2;
			t1 = ((SY.wmaster >> 16) * (slot + 256)) >> 8;
			t2 = (wm * t1) >> 8;
			mR = t2 > 0xFFFF ? 0xFFFF : t2;
		}
		if (level < -5) T = 0;
		else if (level > 3071) T = 510;
		else T = level_T[div_tz(level, 6)];
		gL = (mul_clamp(mL, mul_clamp(w5 & 0xFFFF, T) & 0x1FF) * 6) & 0xFFFF;
		gR = (mul_clamp(mR, mul_clamp(w5 >> 16, T) & 0x1FF) * 6) & 0xFFFF;
		mono = gL == gR || ym;
		g = (gL + gR) >> 1;
		/* the samples */
		endpos = (pos + 160 * step) >> 8;
		fast = endpos <= len;
		for (f = 0; f < 160; f++)
		{
			uint32_t idx;
			int32_t s, ol, orr;
			pos += step;
			idx = pos >> 8;
			if (!fast && idx >= len)
			{
				if (loop == 0xFFFFFFFFu)
				{
					ended = 1;
					break;
				}
				pos = loop << 8;
				idx = loop & 0xFFFFFF;
			}
			s = (int8_t)cram[(base + idx) & (CRAM_SIZE - 1)];
			if (mono)
				ol = orr = s16(div_tz((int32_t)g * s, 256));
			else
			{
				ol = s16(div_tz((int32_t)gL * s, 256));
				orr = s16(div_tz((int32_t)gR * s, 256));
			}
			bus_bgm[f][0] = s16(bus_bgm[f][0] + ol);
			bus_bgm[f][1] = s16(bus_bgm[f][1] + orr);
			lastl = ol;
			lastr = orr;
			any = 1;
		}
		if (ended)
		{
			VW(v, 8) = w8 & ~0xFFu;	/* ENV_STATE := 0 */
			if (mono || !any)
				lastl = lastr = 0;
		}
		/* the declick ramp, with the LAST of the block before */
		if (declick)
		{
			uint32_t c = declick > 160 ? 160 : declick, k;
			for (k = 0; k < c; k++)
			{
				int32_t m = (int32_t)(c - k);
				bus_bgm[k][0] = s16(bus_bgm[k][0] + s16(div_tz(m * 32 * old_l, 256)));
				bus_bgm[k][1] = s16(bus_bgm[k][1] + s16(div_tz(m * 32 * old_r, 256)));
			}
			VW(v, 4) = w4 & 0xFFFF;	/* DECLICK := 0 */
		}
		VW(v, 0) = pos;
		VW(v, 6) = ((uint32_t)(uint16_t)lastr << 16) | (uint16_t)lastl;
	}
}

/* ---- B6: the 8 SFX channels (24 kHz, 80 samples a block) ---- */
static void syn_sfx(int ym)
{
	uint32_t gml, gmr;
	int c;
	if (!((SY.flags >> 2) & 1))
		return;
	gml = mul_clamp(SY.smaster & 0xFFFF, SY.smcfg & 0xFFFF);
	gmr = mul_clamp(SY.smaster >> 16, SY.smcfg & 0xFFFF);
	for (c = 0; c < 8; c++)
	{
		uint32_t fmt = SW(c, 4), delay = SW(c, 7) & 0xFFFF;
		uint32_t ptr, base, pos, len, gl, gr, loopf, filt, n, i, rate, h0, h1, fmt8;
		int16_t y;
		int ended, mono;
		if (!(fmt >> 16))
			continue;	/* ID 0: free */
		if (delay)
		{
			SW(c, 7) = delay - 1;
			continue;
		}
		ptr = SW(c, 0) & 0x3FFFFF;
		base = SW(c, 1) & 0x3FFFFF;
		pos = SW(c, 2);
		len = SW(c, 3);
		loopf = SW(c, 6) & 0xFF;
		filt = (SW(c, 6) >> 8) & 7;
		y = (int16_t)(SW(c, 6) >> 16);
		fmt8 = (fmt & 0xFF) == 1;
		rate = (fmt >> 8) & 0xFF;
		if (pos >= len)
		{
			n = 0;
			ended = 1;
		}
		else
		{
			n = (len >= pos + 80) ? 80 : len - pos;
			gl = mul_clamp(gml, SW(c, 5) & 0xFFFF);
			gr = mul_clamp(gmr, SW(c, 5) >> 16);
			mono = gl == gr || ym;
			{
				int rate_ok = rate >= 1 && rate <= 5;
				uint32_t wcur = 0, part = 0, hc = 0, need = 1, g = (gl + gr) >> 1;
				h0 = rate & 7;
				h1 = rate == 3 ? 2 : (rate & 7);
				for (i = 0; i < n; i++)
				{
					int32_t x = 0, v, ol, orr;
					uint32_t hl;
					if (rate_ok)
					{
						if (need)
						{
							wcur = cr16(ptr);
							ptr = (ptr + 2) & 0x3FFFFF;
							need = 0;
							part = 0;
							hc = 0;
						}
						if (fmt8)
							x = sfx8_tab[(part & 1) ? (wcur & 0xFF) : (wcur >> 8)];
						else
							x = sfx4_tab[(wcur >> (12 - 4 * part)) & 15];
					}
					switch (filt)
					{
					case 1: v = x + y; y = (int16_t)div_tz(v, 2); break;
					case 2: v = x + 2 * y; y = (int16_t)div_tz(v, 3); break;
					case 3: v = x + 3 * y; y = (int16_t)div_tz(v, 4); break;
					case 4: v = x + 4 * y; y = (int16_t)div_tz(v, 5); break;
					case 5: v = x + 7 * y; y = (int16_t)div_tz(v, 8); break;
					default: y = (int16_t)x; break;
					}
					if (mono)
						ol = orr = s16(div_tz((int32_t)y * (int32_t)g, 256));
					else
					{
						ol = s16(div_tz((int32_t)y * (int32_t)gl, 256));
						orr = s16(div_tz((int32_t)y * (int32_t)gr, 256));
					}
					bus_sfx[i][0] = s16(bus_sfx[i][0] + ol);
					bus_sfx[i][1] = s16(bus_sfx[i][1] + orr);
					/* the next sample's part / hold */
					if (rate_ok)
					{
						hl = (part & 1) ? h1 : h0;
						if (hc + 1 >= hl)
						{
							hc = 0;
							if (fmt8 ? (part & 1) : (part == 3))
								need = 1;
							else
								part++;
						}
						else
							hc++;
					}
				}
			}
			pos += n;
			ended = pos >= len;
		}
		{
			int rew = ended && loopf;
			SW(c, 0) = rew ? base : ptr;
			SW(c, 2) = rew ? 0 : pos;
			SW(c, 6) = (SW(c, 6) & 0xFFFF) | ((uint32_t)(uint16_t)y << 16);
			if (ended && !loopf)
				SW(c, 4) = fmt & 0xFFFF;	/* ID := 0 */
		}
	}
}

/* ---- B8: the output stage into dac_buf ---- */
static void syn_output(uint32_t idx, int ym)
{
	int i, h;
	int dtwin = (SY.config >> 3) & 1;
	for (i = 0; i < 80; i++)
		for (h = 0; h < 2; h++)
		{
			int f = 2 * i + h;
			uint32_t e = (idx + f) % 1920;
			if (ym)
			{
				int32_t x = s16(bus_bgm[f][0] + bus_sfx[i][0]);
				int32_t *stt = h ? &SY.ymf_b : &SY.ymf_a;
				if (x < -0x1FFF) x = -0x1FFE;
				else if (x > 0x1FFF) x = 0x1FFE;
				*stt = s16(div_tz(*stt + x, 2));
				{
					int32_t ci = *stt;
					if (!dtwin) ci = ci < -8192 ? -8192 : ci > 8191 ? 8191 : ci;
					cw16(CR_DACBUF_L + 2 * e, (uint16_t)(cr16(CR_CURVE_CTR + 2 * ci) >> 4));
				}
			}
			else
			{
				int32_t cl = div_tz(bus_bgm[f][0], 2) + bus_sfx[i][0];
				int32_t cr = div_tz(bus_bgm[f][1], 2) + bus_sfx[i][1];
				if (!dtwin)
				{
					cl = cl < -8192 ? -8192 : cl > 8191 ? 8191 : cl;
					cr = cr < -8192 ? -8192 : cr > 8191 ? 8191 : cr;
				}
				cw16(CR_DACBUF_L + 2 * e, cr16(CR_CURVE_CTR + 2 * cl));
				cw16(CR_DACBUF_R + 2 * e, cr16(CR_CURVE_CTR + 2 * cr));
			}
		}
}

/* one block, whole (mix_block's steps in the chip's order) */
static void syn_block(uint32_t idx, int ym)
{
	syn_env();
	syn_echo_prefill(0, ym);
	syn_wave(ym);
	syn_echo_write(0);
	syn_echo_prefill(1, ym);
	syn_sfx(ym);
	if ((SY.flags >> 2) & 1)
		syn_echo_write(1);
	syn_output(idx, ym);
}

/* ---- B2: the TIM6 decision (paprium_synth_tim6) ---- */
static void syn_decide(uint32_t pos)
{
	uint32_t nb = SY.nblk, k1, mix = 0, idx = 0;
	if (!SY.path)
	{
		uint32_t c1 = pos >= SY.half;
		k1 = SY.cnt;
		if (SY.cur != c1)
		{
			SY.cur = c1;
			SY.fill = pos < SY.half;
			k1 = 0;
		}
		SY.cnt = k1;
		if (SY.half == 0)
		{
			if (k1 < nb) SY.cnt = k1 + 1;
		}
		else if (k1 < nb)
		{
			mix = 1;
			idx = (SY.fill ? SY.half : 0) + 160 * k1;
			SY.cnt = k1 + 1;
			SY.blk = (SY.blk + 1) & 0xFFF;
		}
	}
	else
	{
		if (SY.fp && SY.cnt < nb)
		{
			if (SY.half)
			{
				mix = 1;
				idx = (SY.fill ? SY.half : 0) + 160 * SY.cnt;
				SY.blk = (SY.blk + 1) & 0xFFF;
			}
			SY.cnt++;
		}
		else
		{
			k1 = SY.cnt;
			if (SY.fp)
			{
				SY.fp = 0; SY.cur = 0; SY.fill = 0; k1 = 0;
			}
			SY.cnt = k1;
			if (k1 < nb)
			{
				if (SY.half)
				{
					mix = 1;
					idx = (SY.fill ? SY.half : 0) + 160 * k1;
					SY.blk = (SY.blk + 1) & 0xFFF;
				}
				SY.cnt = k1 + 1;
			}
		}
	}
	if (mix)
		syn_block(idx, SY.path);
}

/* the queued TIM6 instants that may be serviced now (DONE reached, TIMEOUT, or a full queue) */
static void syn_service(void)
{
	while (SY.q_n)
	{
		uint32_t h = SY.q_rp & 7;
		int ok = (int16_t)(lm.done - SY.q[h].need) >= 0;
		int tmo = lm.cycles - SY.q[h].ts >= SY.timeout;
		if (!ok && !tmo && SY.q_n < 8)
			break;
		SY.q_rp = (SY.q_rp + 1) & 7;
		SY.q_n--;
		syn_decide((SY.dtrun && SY.half) ? mod1920((int32_t)SY.q[h].pc - (int32_t)SY.dt_off) : 0);
		lm.cause |= 0x10;	/* CAUSE.BLK: BUSY fell */
		update_lines();
	}
}

/* the DT stand-in (DTOUT): code -> s16 */
static int16_t syn_dtout(int ch, uint32_t code)
{
	int32_t x = (int32_t)(code & 0xFFF) - 2047, y;
	uint32_t gain = SY.dtout & 0xFFFF, dck = (SY.dtout >> 17) & 15;
	if (dck)
	{
		int64_t lp = SY.lp[ch];
		int32_t xin = x;
		x -= (int32_t)((lp + 0x8000) >> 16);
		lp += (((int64_t)xin << 16) - lp) >> dck;
		SY.lp[ch] = lp;
	}
	y = (int32_t)(((int64_t)x * gain) >> 8);
	if ((SY.dtout >> 16) & 1)
		y = -y;
	return (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
}

static void syn_strobe(void)
{
	int16_t l = 0, r = 0;
	if (SY.dtrun)
	{
		uint32_t e = syn_live_idx();
		l = syn_dtout(0, cr16(CR_DACBUF_L + 2 * e));
		r = syn_dtout(1, cr16(CR_DACBUF_R + 2 * e));
	}
	if (syn_out_n < SYN_OUT_MAX)
	{
		syn_out[0][syn_out_n] = l;
		syn_out[1][syn_out_n] = r;
		syn_out_n++;
	}
	SY.pc = SY.pc == 1919 ? 0 : SY.pc + 1;
}

static void syn_tim6(void)
{
	if (SY.q_n >= 8)
		syn_service();	/* a full queue's head goes first */
	if (SY.q_n < 8)
	{
		uint32_t w = (SY.q_rp + SY.q_n) & 7;
		SY.q[w].ts = lm.cycles;
		SY.q[w].pc = SY.pc;
		SY.q[w].need = lm.arr & 0xFFFF;
		SY.q_n++;
	}
	syn_service();
}

/* the timebase up to now (from rv_step) */
static void syn_events(void)
{
	for (;;)
	{
		uint64_t a = syn_t8(SY.n8), b = syn_t6(SY.n6);
		if (a <= b)
		{
			if (a > lm.cycles)
				break;
			syn_strobe();
			SY.n8++;
		}
		else
		{
			if (b > lm.cycles)
				break;
			syn_tim6();
			SY.n6++;
		}
	}
	if (SY.q_n)
		syn_service();	/* timeouts */
	syn_schedule();
}

/* an arrival (a 68000 write to $1FEA / $1FEC, ARR already counted): its strobe count */
static void syn_arrival(void)
{
	SY.stamp[lm.arr & 31] = SY.pc;
	if (SY.st_n < 32)
		SY.st_n++;
}

/* CONFIG: the scheduler half of the chip's 88 configuration (3.10.2) */
static void syn_config(void)
{
	uint32_t mode = SY.config & 3, pal = (SY.config >> 2) & 1, seq = SY.config >> 16;
	uint32_t dist = (lm.arr - seq) & 0xFFFF;
	uint32_t stamp = (dist > 31 || dist >= SY.st_n) ? SY.pc : SY.stamp[seq & 31];
	if (mode == 1)
	{
		SY.path = 0; SY.half = 960; SY.nblk = 6;
		SY.fill = 1; SY.cur = 0; SY.cnt = 0xFF;
		if (!SY.dtrun)
			SY.dt_off = mod1920((int32_t)stamp - (int32_t)SY.dt_hold);
		SY.dtrun = 1;
	}
	else if (mode == 2)
	{
		SY.path = 1; SY.half = pal ? 960 : 800; SY.nblk = pal ? 6 : 5;
		SY.fill = 1; SY.cur = 0; SY.cnt = 0xFF;
		if (SY.dtrun)
			SY.dt_hold = mod1920((int32_t)stamp - (int32_t)SY.dt_off);
		SY.dtrun = 0;
	}
	else
	{
		SY.half = 0;
		if (SY.dtrun)
			SY.dt_hold = mod1920((int32_t)stamp - (int32_t)SY.dt_off);
		SY.dtrun = 0;
	}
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
	case 0x004: return SY.config & 0xFFFF000Fu;
	case 0x008: return SY.flags & 0x3F;
	case 0x00C: return SY.wmaster;
	case 0x010: return SY.wboost;
	case 0x014: return SY.smaster;
	case 0x018: return SY.smcfg & 0xFFFF;
	case 0x01C: return SY.echob;
	case 0x020: return SY.echos;
	case 0x028: return (lm.done << 16) | (lm.arr & 0xFFFF);
	case 0x02C: return lm.done & 0xFFFF;
	case 0x030:	/* STATUS: BUSY / RUN are 0 between our (atomic) blocks */
		return (SY.blk & 0xFFF) << 16 | (SY.q_n & 15) << 5 | SY.cur << 4 | SY.fill << 3 | SY.fp << 2;
	case 0x034: return syn_live_idx();
	case 0x038: return ((uint32_t)(uint16_t)SY.ymf_b << 16) | (uint16_t)SY.ymf_a;
	case 0x03C: return SY.dtout & 0x1FFFFF;
	case 0x044: return SY.timeout & 0xFFFFFF;
	case 0x048: return lm.seqlat;
	case 0x04C: return (SY.half << 16) | (SY.nblk << 8) | (SY.cnt & 0xFF);
	default: return 0;
	}
}

static const uint32_t vmask[16] = { ~0u, ~0u, ~0u, 0x3FFFFF, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, 0, 0, 0, 0, 0 };
static const uint32_t smask[16] = { 0x3FFFFF, 0x3FFFFF, ~0u, ~0u, ~0u, ~0u, ~0u, 0xFFFF, 0, 0, 0, 0, 0, 0, 0, 0 };

static void synth_write(uint32_t a, uint32_t d, uint32_t lanes)
{
	uint32_t o = a & 0xFFC;
	if (o >= 0xA00)
		return;
	if (o >= 0x400)
	{
		uint32_t i = (o - 0x400) >> 2, *p = &lm.sy[0x100 + i];
		uint32_t m = i < 0x100 ? vmask[i & 15] : smask[i & 15];
		*p = merge_lanes(*p, d, lanes) & m;
		return;
	}
	switch (o)
	{
	case 0x004: SY.config = merge_lanes(SY.config, d, lanes) & 0xFFFF000Fu; syn_config(); break;
	case 0x008: SY.flags = merge_lanes(SY.flags, d, lanes) & 0x3F; break;
	case 0x00C: SY.wmaster = merge_lanes(SY.wmaster, d, lanes); break;
	case 0x010: SY.wboost = merge_lanes(SY.wboost, d, lanes); break;
	case 0x014: SY.smaster = merge_lanes(SY.smaster, d, lanes); break;
	case 0x018: SY.smcfg = merge_lanes(SY.smcfg, d, lanes) & 0xFFFF; break;
	case 0x01C: SY.echob = merge_lanes(SY.echob, d, lanes); break;
	case 0x020: SY.echos = merge_lanes(SY.echos, d, lanes); break;
	case 0x024: if (lanes & 1) SY.fp = d & 1; break;
	case 0x02C: lm.done = merge_lanes(lm.done, d, lanes) & 0xFFFF; syn_service(); break;
	case 0x034:
		if (lanes & 3)
		{
			uint32_t pidx = merge_lanes(syn_live_idx(), d, lanes & 3) & 0x7FF;
			if (pidx >= 1920) pidx = 0;
			if (SY.dtrun) SY.dt_off = mod1920((int32_t)SY.pc - (int32_t)pidx);
			else SY.dt_hold = pidx;
		}
		break;
	case 0x038:
	{
		uint32_t v = merge_lanes(((uint32_t)(uint16_t)SY.ymf_b << 16) | (uint16_t)SY.ymf_a, d, lanes);
		SY.ymf_a = (int16_t)(v & 0xFFFF);
		SY.ymf_b = (int16_t)(v >> 16);
		break;
	}
	case 0x03C: SY.dtout = merge_lanes(SY.dtout, d, lanes) & 0x1FFFFF; break;
	case 0x044: SY.timeout = merge_lanes(SY.timeout, d, lanes) & 0xFFFFFF; break;
	default: break;
	}
}

/* ======================= the bus ======================= */

/* the idle skip (27.12, as FBNeo's): see lm_idle_skip */
static uint32_t idle_pc = 0xFFFFFFFFu;	/* the firmware's thread loop (jal l3_thread; j .), when recognised */
static int probing, probe_fail;
static uint32_t probe_hash;
static uint64_t idle_horizon;		/* the passes are alike up to here (0: unknown) */
static void idle_forget(void) { idle_horizon = 0; }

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
	if (probing && r == 0x06)
		probe_fail = 1;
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

static void probe_write(uint32_t a, uint32_t v, int n);

static void bus_write(uint32_t a, uint32_t v, int n)
{
	uint32_t r = a >> 24, d = bus_data(v, n), lanes = lanes_of(a, n);
	if (probing)
	{
		probe_write(a, v, n);
		if (probe_fail)
			return;
		probing = 0;	/* the store leaves memory as it is: done for its cost */
		bus_write(a, v, n);
		probing = 1;
		return;
	}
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
	if (probing)
		probe_fail = 1;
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
	if (probing)
		probe_fail = 1;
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
	if (probing)
	{
		probe_hash = (probe_hash ^ pc) * 0x01000193u;
		goto fetch;
	}
	if (lm.cycles >= syn_next)
		syn_events();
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

fetch:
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

/* the idle skip: the firmware has nothing to do most of the time and spins in its thread loop, polling memory and
   the timer. When one pass of that loop changes nothing, the passes up to the next interrupt or synth event are
   skipped at their exact cost (cycles and instructions), as FBNeo does. A pass is probed on a copy of the state:
   no interrupt, no store that would change memory, no synth access, no CSR write, the callee-saved registers as
   they were when it is back at the loop. Passes depend on the timer only through comparisons that flip once, so
   equal probes (cost, instructions, the path) at the first and the last pass mean the passes between are equal.
   The last passes run for real, so the registers are the ones they would have been */
typedef struct { uint64_t cost, insns; uint32_t hash; } lm_pass;
static lm_pass idle_pass;
static uint64_t idle_cost;
static int idle_backoff, idle_wait;
static lm_t probe_save;

static void probe_write(uint32_t a, uint32_t v, int n)
{
	uint8_t *p = NULL;
	uint32_t m;
	switch (a >> 24)
	{
	case 0x00: return;
	case 0x80: if (wram_locked(a)) return; p = wram + (a & 0xFFFF); break;
	case 0x02: if (a & 0x800000) return; p = ramdp + (a & 0x1FFF); break;
	case 0x03: p = ws + (a & (WS_SIZE - 1)); break;
	case 0x04: if (a & 0x800000) return; p = Rom_Data + (a & 0x7FFFFF & Rom_Mask); break;
	case 0x05: p = bat + (a & (BAT_SIZE - 1)); break;
	case 0x08:
		if ((lm.xcfg & 0x10000) && (a & (XRAM_SIZE - 1)) < 0x10000) return;
		p = xram + (a & (XRAM_SIZE - 1));
		break;
	case 0x09: p = cram + (a & (CRAM_SIZE - 1)); break;
	default: probe_fail = 1; return;
	}
	m = n == 4 ? 0xFFFFFFFFu : n == 2 ? 0xFFFFu : 0xFFu;
	if (((n == 4 ? rd32(p) : n == 2 ? rd16(p) : *p) & m) != (v & m))
		probe_fail = 1;
}

/* one pass of the thread loop as if it started at the given time */
static int lm_probe(uint64_t start, lm_pass *r)
{
	static const uint8_t live[] = { 2, 3, 4, 8, 9, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27 };
	int ok, bf = bus_fault;
	unsigned i;
	memcpy(&probe_save, &lm, sizeof(lm));
	lm.cycles = start;
	probing = 1;
	probe_fail = 0;
	probe_hash = 0x811C9DC5u;
	do
		rv_step();
	while (!probe_fail && lm.pc != idle_pc && lm.cycles < start + 0x4000);
	probing = 0;
	ok = !probe_fail && lm.pc == idle_pc && lm.cycles < start + 0x4000;
	for (i = 0; i < sizeof(live) && ok; i++)
		if (lm.x[live[i]] != probe_save.x[live[i]])
			ok = 0;
	r->cost = lm.cycles - start;
	r->insns = lm.instret - probe_save.instret;
	r->hash = probe_hash;
	memcpy(&lm, &probe_save, sizeof(lm));
	bus_fault = bf;
	return ok;
}

static int lm_probe_same(uint64_t start, const lm_pass *p0)
{
	lm_pass p;
	return lm_probe(start, &p) && p.cost == p0->cost && p.insns == p0->insns && p.hash == p0->hash;
}

static void lm_idle_skip(uint64_t limit)
{
	uint64_t now = lm.cycles, n, k, far;
	if (!(lm.mstatus & 8) || ((irq_lines & lm.mie) | lm.irq_buf))
		return;
	if (now >= timer_fire || now >= syn_next)
		return;
	far = now + 0x100000;
	if (timer_fire < far) far = timer_fire;
	if (syn_next < far) far = syn_next;
	if (limit > far) limit = far;

	if (idle_horizon && now <= idle_horizon)
	{
		k = (limit - now) / idle_pass.cost;
		if (k < 3)
			return;
		n = (idle_horizon - now) / idle_pass.cost;
		if (n > k - 1) n = k - 1;
	}
	else
	{
		lm_pass p0;
		uint64_t m;
		idle_horizon = 0;
		if (idle_wait) { idle_wait--; return; }
		if (idle_cost && (limit - now) / idle_cost < 3)
			return;	/* too short to gain anything */
		if (!lm_probe(now, &p0) || p0.cost == 0)
		{
			idle_backoff = idle_backoff ? (idle_backoff < 64 ? idle_backoff * 2 : 64) : 1;
			idle_wait = idle_backoff;
			return;
		}
		idle_backoff = 0;
		idle_cost = p0.cost;
		k = (limit - now) / p0.cost;
		if (k < 3)
			return;
		/* how far the passes stay alike (up to the timer, the next synth event or about a frame), so the next
		   slices need no probe */
		m = (far - now) / p0.cost;
		if (m < k) m = k;
		m--;
		if (!lm_probe_same(now + m * p0.cost, &p0))
		{
			uint64_t lo = 0, hi = m;	/* pass lo is like pass 0, pass hi is not */
			while (hi - lo > 1)
			{
				uint64_t mid = lo + (hi - lo) / 2;
				if (lm_probe_same(now + mid * p0.cost, &p0)) lo = mid; else hi = mid;
			}
			m = lo;
		}
		idle_pass = p0;
		idle_horizon = now + m * p0.cost;
		n = m < k - 1 ? m : k - 1;
	}
	lm.cycles += n * idle_pass.cost;
	lm.instret += n * idle_pass.insns;
}

static int idle_skip_on = 1;

static void lm_run_until(uint64_t target)
{
	while (lm.cycles < target)
	{
		if (lm.pc == idle_pc && idle_skip_on)
			lm_idle_skip(target);
		rv_step();
	}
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
	syn_arrival();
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
	idle_forget();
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
	idle_forget();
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

static uint32_t fw_file_crc;	/* the firmware file's CRC32 (as on disk; 28.12: the cache image's name) */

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
	fw_file_crc = crc32_ieee(raw, sizeof(raw));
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
/* 28.12: the cache folder (Settings > Directories > CACHE, [General] Cache path; core_config.cpp): data/cache/ or
   ~/.cache/gens64/. The sound bank image goes there as paprium_sound_<firmware CRC>.cache (another firmware, another
   image); without the folder (gens-movietest) beside the firmware as before */
char Cache_Dir[1024];
#ifdef _WIN32
#include <direct.h>
static void lm_mkdir(const char *d) { _mkdir(d); }
#else
#include <sys/stat.h>
static void lm_mkdir(const char *d) { mkdir(d, 0777); }
#endif
static void bank_image_path(char *p, size_t n)
{
	if (Cache_Dir[0])
		snprintf(p, n, "%spaprium_sound_%08x.cache", Cache_Dir, (unsigned) fw_file_crc);
	else
		snprintf(p, n, "%spaprium_sound.cache", bank_dir);
}

static int bank_image_read(const char *p)
{
	FILE *f = fopen(p, "rb");
	int ok = 0;
	if (!f)
		return 0;
	if (fread(bank_image, 1, BANK_IMAGE, f) == BANK_IMAGE && rd32(bank_image) == 0x52504150u &&
		rd32(bank_image + 4) == 0x31444E53u)
		ok = 1;
	fclose(f);
	return ok;
}

static void bank_image_load_file(void)
{
	char p[1100];
	if (bank_image_ok)
		return;
	bank_image_path(p, sizeof(p));
	if (bank_image_read(p))
	{
		bank_image_ok = 1;
		return;
	}
	if (Cache_Dir[0])
	{
		/* the image of before 28.12, beside the firmware: taken, and written to the cache */
		char old[1100];
		FILE *f;
		snprintf(old, sizeof(old), "%spaprium_sound.cache", bank_dir);
		if (!bank_image_read(old))
			return;
		bank_image_ok = 1;
		lm_mkdir(Cache_Dir);
		f = fopen(p, "wb");
		if (f)
		{
			fwrite(bank_image, 1, BANK_IMAGE, f);
			fclose(f);
		}
	}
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
	if (Cache_Dir[0])
		lm_mkdir(Cache_Dir);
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
	syn_reset();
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
	/* the idle skip's loop (Little-Man 1.x: jal l3_thread; j 0xD64), as FBNeo recognises it */
	idle_pc = (rd32(irom + 0xD64) == 0xDC5FF0EFu && rd32(irom + 0xD68) == 0xFFDFF06Fu) ? 0xD64 : 0xFFFFFFFFu;
	idle_skip_on = !getenv("GENS64_PAPRIUM_NO_IDLE_SKIP");
	idle_forget();
	idle_cost = 0;
	idle_backoff = idle_wait = 0;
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
		{
			uint32_t crc = fw_file_crc;
			bad = fw_load(path, why, sizeof(why));
			if (strcmp(bank_dir, dir) || crc != fw_file_crc)
				bank_image_ok = 0;	/* another folder or another firmware: its own image */
		}
		snprintf(bank_dir, sizeof(bank_dir), "%s", dir);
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
	memcpy(lm.magic, "PAPRLM2", 8);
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
		memcpy(lm.magic, "PAPRLM2", 8);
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

/* the Z80's wait for the 68000's bus (Mem_Z80.c): 3 cycles an access with the firmware, as on the console. The
   game's sound driver is cycle-timed: without the wait its loop is 0.6% short of a frame, its read of the packet at
   $1800 drifts through the frame and meets the firmware writing it (FM notes lost or doubled); with it the read sits
   3.1-3.4 ms after VBlank, where the firmware expects it (MCU_INTERFACE 6.2: 3.0-3.4 ms measured) */
#define LM_Z80_BUS_WAIT 3
static void lm_set_z80_wait(void)
{
	Z80_68K_Bus_Wait = lm_on ? LM_Z80_BUS_WAIT : 0;
}

void LM_Detect(void)
{
	lm_power_pending = 1;
	lm_on = 0;
	lm_set_z80_wait();
}

void LM_Power_Next(void)
{
	lm_power_pending = 1;
}

static void ref_take(void);

/* every reset; returns 1 when the firmware runs */
int LM_Reset(void)
{
	int power = lm_power_pending;
	idle_forget();
	if (lm_power_pending)
	{
		lm_power_pending = 0;
		lm_on = Paprium_Use_Firmware ? lm_power_on() : 0;
		lm_set_z80_wait();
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
	if (power)
		ref_take();	/* the reference of the compact states */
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

static int16_t frame_out[2][SYN_OUT_MAX];
static int frame_n;

/* the chip's level against the YM2612: x2.02 (x1.75 fitted to track 01 against its MP3, the soundtrack as the cart
   plays it on a console, then x1.65 by the user's ear: his sliders YM2612 155 / DT 256; 28.12: 30% less, x2.89 was
   too much). The heard output only. */
#define LM_OUT_GAIN_Q8	518

/* the frame's sound (the DT output of the synth, 48 kHz) resampled into the output and added to it */
void LM_Mix(int **buf, int length, int vol)
{
	int i, n = frame_n;
	if (n <= 0 || length <= 0)
		return;
	vol = vol * LM_OUT_GAIN_Q8 >> 8;
	for (i = 0; i < length; i++)
	{
		unsigned long long x = (unsigned long long)i * (unsigned)n * 65536u / (unsigned)length;
		int k = (int)(x >> 16), f = (int)(x & 0xFFFF);
		int k1 = k + 1 < n ? k + 1 : k;
		buf[0][i] += ((frame_out[0][k] + (((frame_out[0][k1] - frame_out[0][k]) * f) >> 16)) * vol) >> 8;
		buf[1][i] += ((frame_out[1][k] + (((frame_out[1][k1] - frame_out[1][k]) * f) >> 16)) * vol) >> 8;
	}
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
	idle_forget();
	lm_run_until(t_end);
	lm.fb = t_end;
	lm.fo = 0;
	/* the frame's sound (48 kHz) for LM_Mix */
	memcpy(frame_out[0], syn_out[0], syn_out_n * sizeof(int16_t));
	memcpy(frame_out[1], syn_out[1], syn_out_n * sizeof(int16_t));
	frame_n = syn_out_n;
	syn_out_n = 0;
	if (getenv("GENS64_PAPRIUM_LM_DEBUG") && lm.vscnt % 60 == 0)
		lm_dbg("LM f%u: syn cfg=%X flags=%X blk=%u q=%u dtrun=%d out=%d dtout=%X wm=%08X wb=%08X sm=%08X | pc=%08X e4=%04X e6=%04X ea=%04X ec=%04X win=%d mini=%d valid=%d rem=%u cause=%X mie=%X mst=%X instr=%llu\n",
			lm.vscnt, SY.config, SY.flags, SY.blk, SY.q_n, SY.dtrun, frame_n, SY.dtout, SY.wmaster, SY.wboost, SY.smaster, lm.pc, lm.r_e4, lm.r_e6, lm.r_ea, lm.r_ec, lm.window_en, lm.mini_view, lm.stream_valid, lm.remaining,
			lm.cause, lm.mie, lm.mstatus, (unsigned long long)lm.instret);
}

void LM_Close(void)
{
	lm_on = 0;
	lm_set_z80_wait();
}

/* ======================= savestate ======================= */

/* the old layout (PAPRLM1 / PAPRLM2 up to 27.12): the state, WRAM, RAMDP, the workspace, the SRAM, CRAM past the
   bank image except the SFX bank (a copy of the ROM made at every boot), the battery; 4.4 MB. Still loaded */
#define CRAM_SAVE_A	BANK_IMAGE
#define CRAM_SAVE_A_END	0x200000
#define CRAM_SAVE_B	0x290000

/* the compact layout (27.12, as FBNeo's): saved whole the state, WRAM, RAMDP, the workspace, the battery and the
   work regions of CRAM and the SRAM (the areas the firmware keeps writing while a game runs). The other pages of
   CRAM and the SRAM are what the power-on boot left (the bank images, the tables, the SFX bank): a page of them is
   saved only when it differs from that reference, in one of LM_SLOTS slots, so the size stays the same for the
   session (rewind, netplay, the movie's states). A state carries the reference's hash: a state of another firmware
   loads with a warning. Measured (the first level, the music test): no page outside the work regions changes */
#define LM_PAGE		0x1000
#define LM_SLOTS	64
static const struct { uint32_t xr, a, b; } lm_work[] = {	/* xr: 0 CRAM, 1 the SRAM */
	{ 0, 0x152000, 0x162000 }, { 0, 0x170000, 0x172000 }, { 0, 0x1B0000, 0x1E0000 }, { 1, 0x18000, 0x1E000 },
};
#define LM_NWORK	(sizeof(lm_work) / sizeof(lm_work[0]))
static uint8_t *ref_cram, *ref_xram;		/* what the power-on boot left */
static uint8_t work_pg[(CRAM_SIZE + XRAM_SIZE) / LM_PAGE];	/* page (CRAM pages, then the SRAM's) in a work region */
static uint32_t ref_hash;
static int ref_ok, ref_warned;

static uint32_t work_size(void)
{
	uint32_t i, n = 0;
	for (i = 0; i < LM_NWORK; i++)
		n += lm_work[i].b - lm_work[i].a;
	return n;
}

#define LM_STATE_BODY	(sizeof(lm_t) + WRAM_SIZE + RAMDP_SIZE + WS_SIZE + BAT_SIZE + work_size() + \
			 LM_SLOTS * (4 + LM_PAGE))

static uint8_t *page_of(uint32_t g, uint8_t **ref)
{
	if (g < CRAM_SIZE / LM_PAGE)
	{
		if (ref) *ref = ref_cram + g * LM_PAGE;
		return cram + g * LM_PAGE;
	}
	g -= CRAM_SIZE / LM_PAGE;
	if (ref) *ref = ref_xram + g * LM_PAGE;
	return xram + g * LM_PAGE;
}

/* after the power-on boot */
static void ref_take(void)
{
	uint32_t i, g, h = 0x811C9DC5u;
	if (!ref_cram)
	{
		ref_cram = (uint8_t *)malloc(CRAM_SIZE);
		ref_xram = (uint8_t *)malloc(XRAM_SIZE);
		if (!ref_cram || !ref_xram)
			return;
	}
	memset(work_pg, 0, sizeof(work_pg));
	for (i = 0; i < LM_NWORK; i++)
		for (g = lm_work[i].a / LM_PAGE; g < lm_work[i].b / LM_PAGE; g++)
			work_pg[g + (lm_work[i].xr ? CRAM_SIZE / LM_PAGE : 0)] = 1;
	memcpy(ref_cram, cram, CRAM_SIZE);
	memcpy(ref_xram, xram, XRAM_SIZE);
	for (g = 0; g < sizeof(work_pg); g++)
	{
		const uint8_t *q;
		if (work_pg[g])
			continue;
		q = page_of(g, NULL);
		for (i = 0; i < LM_PAGE; i++)
			h = (h ^ q[i]) * 0x01000193u;
	}
	ref_hash = h;
	ref_ok = 1;
	ref_warned = 0;
}

int LM_State_Size(void)
{
	return (int)((16 + LM_STATE_BODY + 0xFFF) & ~0xFFFu);
}

static void put32(unsigned char *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static uint32_t get32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

void LM_Save(unsigned char *d)
{
	unsigned char *p = d + 16, *tab;
	uint32_t i, g, n = 0, over = 0;
	memset(d, 0, 16);
	memcpy(d, "PALM", 4);
	d[4] = 3;	/* the compact layout */
	put32(d + 8, ref_hash);
	memcpy(p, &lm, sizeof(lm)); p += sizeof(lm);
	memcpy(p, wram, WRAM_SIZE); p += WRAM_SIZE;
	memcpy(p, ramdp, RAMDP_SIZE); p += RAMDP_SIZE;
	memcpy(p, ws, WS_SIZE); p += WS_SIZE;
	memcpy(p, bat, BAT_SIZE); p += BAT_SIZE;
	for (i = 0; i < LM_NWORK; i++)
	{
		memcpy(p, (lm_work[i].xr ? xram : cram) + lm_work[i].a, lm_work[i].b - lm_work[i].a);
		p += lm_work[i].b - lm_work[i].a;
	}
	tab = p;
	p += LM_SLOTS * 4;
	memset(tab, 0xFF, LM_SLOTS * 4);
	for (g = 0; ref_ok && g < sizeof(work_pg); g++)
	{
		uint8_t *ref, *m;
		if (work_pg[g])
			continue;
		m = page_of(g, &ref);
		if (!memcmp(m, ref, LM_PAGE))
			continue;
		if (n == LM_SLOTS)
		{
			over++;
			continue;
		}
		put32(tab + n * 4, g);
		memcpy(p + n * LM_PAGE, m, LM_PAGE);
		n++;
	}
	put32(d + 12, n);
	if (over)
		Core_Info("Paprium: the state lacks some cart memory (too many changed pages)");
}

static void lm_load_compact(const unsigned char *d)
{
	idle_forget();
	const unsigned char *p = d + 16, *tab;
	uint32_t i, g, n = get32(d + 12);
	if (memcmp(((const lm_t *)p)->magic, "PAPRLM2", 8) || n > LM_SLOTS)
		return;
	if (!ref_ok)
		return;
	if (get32(d + 8) != ref_hash && !ref_warned)
	{
		ref_warned = 1;
		Core_Info("Paprium: the state comes from another firmware start-up");
	}
	memcpy(&lm, p, sizeof(lm)); p += sizeof(lm);
	memcpy(wram, p, WRAM_SIZE); p += WRAM_SIZE;
	memcpy(ramdp, p, RAMDP_SIZE); p += RAMDP_SIZE;
	memcpy(ws, p, WS_SIZE); p += WS_SIZE;
	memcpy(bat, p, BAT_SIZE); p += BAT_SIZE;
	for (i = 0; i < LM_NWORK; i++)
	{
		memcpy((lm_work[i].xr ? xram : cram) + lm_work[i].a, p, lm_work[i].b - lm_work[i].a);
		p += lm_work[i].b - lm_work[i].a;
	}
	tab = p;
	p += LM_SLOTS * 4;
	/* the pages outside the work regions: the reference, then the saved ones */
	for (g = 0; g < sizeof(work_pg); g++)
	{
		uint8_t *ref, *m;
		if (work_pg[g])
			continue;
		m = page_of(g, &ref);
		if (memcmp(m, ref, LM_PAGE))
			memcpy(m, ref, LM_PAGE);
	}
	for (i = 0; i < n; i++)
	{
		g = get32(tab + i * 4);
		if (g < sizeof(work_pg) && !work_pg[g])
			memcpy(page_of(g, NULL), p + i * LM_PAGE, LM_PAGE);
	}
	update_lines();
	syn_schedule();
}

void LM_Load(const unsigned char *d)
{
	const unsigned char *p = d + 16;
	if (memcmp(d, "PALM", 4))
		return;
	idle_forget();
	if (d[4] == 3)
	{
		lm_load_compact(d);
		return;
	}
	if (!memcmp(((const lm_t *)p)->magic, "PAPRLM1", 8))
	{
		/* 27.12 (0ccb6e0 / 81b0a89): no synth state yet, its registers in sy[0x000-0x0FF] */
		size_t a = offsetof(lm_t, syn), b = offsetof(lm_t, fb);
		memcpy(&lm, p, a);
		memcpy((char *)&lm + b, p + a, sizeof(lm_t) - b);
		p += sizeof(lm_t) - sizeof(syn_t);
		memcpy(lm.magic, "PAPRLM2", 8);
		{
			uint32_t arr = lm.arr, done = lm.done, seqlat = lm.seqlat;
			syn_reset();
			lm.arr = arr; lm.done = done; lm.seqlat = seqlat;
		}
		SY.config = lm.sy[1]; SY.flags = lm.sy[2] & 0x3F; SY.wmaster = lm.sy[3]; SY.wboost = lm.sy[4];
		SY.smaster = lm.sy[5]; SY.smcfg = lm.sy[6] & 0xFFFF; SY.echob = lm.sy[7]; SY.echos = lm.sy[8];
		SY.ymf_a = (int16_t)lm.sy[0xE]; SY.ymf_b = (int16_t)(lm.sy[0xE] >> 16); SY.dtout = lm.sy[0xF];
		SY.timeout = lm.sy[0x11] ? lm.sy[0x11] : CLK_HZ / 200;
		syn_config();
		memset(lm.sy, 0, 0x100 * 4);
	}
	else if (memcmp(((const lm_t *)p)->magic, "PAPRLM2", 8))
		return;
	else
	{
		memcpy(&lm, p, sizeof(lm));
		p += sizeof(lm);
	}
	memcpy(wram, p, WRAM_SIZE); p += WRAM_SIZE;
	memcpy(ramdp, p, RAMDP_SIZE); p += RAMDP_SIZE;
	memcpy(ws, p, WS_SIZE); p += WS_SIZE;
	memcpy(xram, p, XRAM_SIZE); p += XRAM_SIZE;
	memcpy(cram + CRAM_SAVE_A, p, CRAM_SAVE_A_END - CRAM_SAVE_A); p += CRAM_SAVE_A_END - CRAM_SAVE_A;
	memcpy(cram + CRAM_SAVE_B, p, CRAM_SIZE - CRAM_SAVE_B); p += CRAM_SIZE - CRAM_SAVE_B;
	memcpy(bat, p, BAT_SIZE);
	update_lines();
	syn_schedule();
}
