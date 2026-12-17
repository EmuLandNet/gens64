// gens64: Tools > Tracer tools of Gens.exe in gens-fltk (G_main.cpp: ID_CHANGE_TRACE, ID_CHANGE_HOOK,
// ReadHookRamFiles). The tracers themselves are those of Gens.exe (win32/tracer.cpp, tracer_cd.cpp,
// built with GENS64_FLTK): Trace writes every executed instruction (up to 64 times per address) with
// the registers to trace.log (trace_cd.log: the Sega CD 68000); Hook RAM writes the accesses in the
// ranges of hook_log.txt (hook_log_cd.txt) to hook.txt (hook_cd.txt).
// Difference from Gens.exe: the files are in the folder of the program (Gens.exe: the current folder,
// normally the same).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fltk_gui.h"
#include "core_host.h"
#include "core_state.h"
#include "gens.h"
#include "vdp_io.h"

#define STATES 3
unsigned int *rd_mode, *wr_mode, *ppu_mode, *pc_mode;
unsigned int *rd_low, *rd_high;
unsigned int *wr_low, *wr_high;
unsigned int *ppu_low, *ppu_high;
unsigned int *pc_low, *pc_high;
unsigned int *pc_start;

unsigned int *rd_mode_cd, *wr_mode_cd, *ppu_mode_cd, *pc_mode_cd;
unsigned int *rd_low_cd, *rd_high_cd;
unsigned int *wr_low_cd, *wr_high_cd;
unsigned int *ppu_low_cd, *ppu_high_cd;
unsigned int *pc_low_cd, *pc_high_cd;
unsigned int *pc_start_cd;

bool trace_map = 0;
bool hook_trace = 0;

FILE *fp_hook, *fp_hook_cd;
FILE *fp_trace, *fp_trace_cd;
char *mapped;
char *mapped_cd;

// the tracers (win32/tracer.cpp, tracer_cd.cpp)
extern "C" {
	void trace_read_byte(); void trace_read_word(); void trace_read_dword();
	void trace_write_byte(); void trace_write_word(); void trace_write_dword();
	void trace_write_vram_byte(); void trace_write_vram_word();
	void trace_read_vram_byte(); void trace_read_vram_word();
	void GensTrace();
	void trace_read_byte_cd(); void trace_read_word_cd(); void trace_read_dword_cd();
	void trace_write_byte_cd(); void trace_write_word_cd(); void trace_write_dword_cd();
	void GensTrace_cd();
}

static void path_of(char *dst, size_t size, const char *name)
{
	snprintf(dst, size, "%s%s", Gens_Path, name);
}

// the ranges of hook_log.txt: "hook_pc1 <mode> <low> <high>" ... "hook_ppu3 ..." (hexadecimal), in the
// order pc, rd, wr, ppu
static void read_ranges(const char *name, unsigned int **mode[4], unsigned int **low[4], unsigned int **high[4],
	unsigned int **start)
{
	char path[1100];
	path_of(path, sizeof(path), name);
	FILE *f = fopen(path, "r");
	if (!f)
		return;
	for (int k = 0; k < 4; k++)
		if (!*mode[k])
		{
			*mode[k] = new unsigned int[STATES]();
			*low[k] = new unsigned int[STATES]();
			*high[k] = new unsigned int[STATES]();
		}
	if (!*start)
		*start = new unsigned int[STATES]();
	static const char *names[4] = { "hook_pc", "hook_rd", "hook_wr", "hook_ppu" };
	for (int k = 0; k < 4; k++)
		for (int i = 0; i < STATES; i++)
		{
			char fmt[32];
			snprintf(fmt, sizeof(fmt), "%s%d %%x %%x %%x\n", names[k], i + 1);
			if (fscanf(f, fmt, &(*mode[k])[i], &(*low[k])[i], &(*high[k])[i]) != 3)
				break;
		}
	for (int i = 0; i < STATES; i++)
		(*start)[i] = 0;
	fclose(f);
}

// ReadHookRamFiles: read again on every start of Hook RAM (the files can be changed meanwhile)
static void read_hook_ram_files(void)
{
	unsigned int **mode[4] = { &pc_mode, &rd_mode, &wr_mode, &ppu_mode };
	unsigned int **low[4] = { &pc_low, &rd_low, &wr_low, &ppu_low };
	unsigned int **high[4] = { &pc_high, &rd_high, &wr_high, &ppu_high };
	read_ranges("hook_log.txt", mode, low, high, &pc_start);
	unsigned int **mode_cd[4] = { &pc_mode_cd, &rd_mode_cd, &wr_mode_cd, &ppu_mode_cd };
	unsigned int **low_cd[4] = { &pc_low_cd, &rd_low_cd, &wr_low_cd, &ppu_low_cd };
	unsigned int **high_cd[4] = { &pc_high_cd, &rd_high_cd, &wr_high_cd, &ppu_high_cd };
	read_ranges("hook_log_cd.txt", mode_cd, low_cd, high_cd, &pc_start_cd);
}

static FILE *open_log(const char *name)
{
	char path[1100];
	path_of(path, sizeof(path), name);
	return fopen(path, "a");
}

static void toggle_trace(void)
{
	trace_map = !trace_map;
	if (trace_map)
	{
		if (!fp_trace)
		{
			fp_trace = open_log("trace.log");
			if (!fp_trace)
			{
				trace_map = false;
				Gui_Info("Cannot open trace.log", 4000, true);
				return;
			}
			mapped = new char[0x100 * 0x10000]();
			fprintf(fp_trace, "TRACE STARTED\n\n");
		}
		if (SegaCD_Started && !fp_trace_cd)
		{
			fp_trace_cd = open_log("trace_cd.log");
			if (fp_trace_cd)
			{
				mapped_cd = new char[0x100 * 0x10000]();
				fprintf(fp_trace_cd, "TRACE STARTED\n\n");
			}
		}
	}
	else
	{
		if (fp_trace)
		{
			fprintf(fp_trace, "\nTRACE STOPPED\n\n");
			fclose(fp_trace);
			delete[] mapped;
			mapped = NULL;
			fp_trace = NULL;
		}
		if (fp_trace_cd)
		{
			fprintf(fp_trace_cd, "\nTRACE STOPPED\n\n");
			fclose(fp_trace_cd);
			delete[] mapped_cd;
			mapped_cd = NULL;
			fp_trace_cd = NULL;
		}
	}
	Gui_Info(trace_map ? "Instruction logging started" : "Instruction logging ended", 4000, true);
}

static void toggle_hook(void)
{
	hook_trace = !hook_trace;
	if (hook_trace)
	{
		read_hook_ram_files();
		if (!fp_hook)
			fp_hook = open_log("hook.txt");
		if (fp_hook)
			fprintf(fp_hook, "MEMORY ACCESS LOGGING STARTED\n\n");
		if (SegaCD_Started)
		{
			if (!fp_hook_cd)
				fp_hook_cd = open_log("hook_cd.txt");
			if (fp_hook_cd)
				fprintf(fp_hook_cd, "MEMORY ACCESS LOGGING STARTED\n\n");
		}
	}
	else
	{
		if (fp_hook && fp_hook != fp_trace)
		{
			fprintf(fp_hook, "\nMEMORY ACCESS LOGGING STOPPED\n\n");
			fclose(fp_hook);
			fp_hook = NULL;
		}
		if (fp_hook_cd && fp_hook_cd != fp_trace_cd)
		{
			fprintf(fp_hook_cd, "\nMEMORY ACCESS LOGGING STOPPED\n\n");
			fclose(fp_hook_cd);
			fp_hook_cd = NULL;
		}
	}
	Gui_Info(hook_trace ? "RAM logging started" : "RAM logging ended", 4000, true);
}

void Gui_Tracer_Command(int command)
{
	if (command == GUI_TRACE)
		toggle_trace();
	else if (command == GUI_HOOK_RAM)
		toggle_hook();
	Gui_Update_Menu();
}

bool Tracer_Active(void)
{
	return trace_map || hook_trace;
}

// the hooks of the core (fltk_host.cpp), while Trace or Hook RAM is on
void Tracer_Exec(int cd)
{
	if (cd)
		GensTrace_cd();
	else
		GensTrace();
}

void Tracer_Access(int what)
{
	switch (what)
	{
	case CORE_TRACE_read_byte: trace_read_byte(); break;
	case CORE_TRACE_write_byte: trace_write_byte(); break;
	case CORE_TRACE_read_byte_cd: trace_read_byte_cd(); break;
	case CORE_TRACE_write_byte_cd: trace_write_byte_cd(); break;
	case CORE_TRACE_read_word: trace_read_word(); break;
	case CORE_TRACE_write_word: trace_write_word(); break;
	case CORE_TRACE_read_word_cd: trace_read_word_cd(); break;
	case CORE_TRACE_write_word_cd: trace_write_word_cd(); break;
	case CORE_TRACE_read_dword: trace_read_dword(); break;
	case CORE_TRACE_write_dword: trace_write_dword(); break;
	case CORE_TRACE_read_dword_cd: trace_read_dword_cd(); break;
	case CORE_TRACE_write_dword_cd: trace_write_dword_cd(); break;
	case CORE_TRACE_read_vram_byte: trace_read_vram_byte(); break;
	case CORE_TRACE_write_vram_byte: trace_write_vram_byte(); break;
	case CORE_TRACE_read_vram_word: trace_read_vram_word(); break;
	case CORE_TRACE_write_vram_word: trace_write_vram_word(); break;
	}
}

// at the end: the logs closed (DeInitDebug)
void Tracer_Close(void)
{
	if (trace_map)
		toggle_trace();
	if (hook_trace)
		toggle_hook();
}
