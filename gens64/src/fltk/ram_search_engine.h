// gens64: the search of RAM Search for gens-fltk (ram_search_engine.cpp, from win32/ram_search.cpp)
#ifndef RAM_SEARCH_ENGINE_H
#define RAM_SEARCH_ENGINE_H
#include <stddef.h>
#include <vector>

#define _68K_RAM_SIZE 64*1024
#define Z80_RAM_SIZE 8*1024
#define _32X_RAM_SIZE 256*1024
#define SEGACD_RAM_PRG_SIZE 512*1024
#define SEGACD_1M_RAM_SIZE 256*1024
#define SEGACD_2M_RAM_SIZE 256*1024
#define MAX_RAM_SIZE (0xD2000)

extern bool Ram_Search_Window_Open;

// the memory (also RAM Watch)
unsigned int ReadValueAtHardwareAddress(unsigned int address, unsigned int size);
bool WriteValueAtHardwareRAMAddress(unsigned int address, unsigned int value, unsigned int size, bool hookless = false);
bool IsHardwareRAMAddressValid(unsigned int address);
bool IsHardwareAddressValid(unsigned int address);

// the search
int Ram_Search_Count(void);
int Ram_Search_Regions(void);
unsigned int Ram_Search_Address(int item);
int Ram_Search_Value(int item);
int Ram_Search_Previous(int item);
int Ram_Search_Changes(int item);
bool Ram_Search_Satisfied(int item);
void Ram_Search_Format(char *out, size_t n, int value, char size, char type);
void Ram_Search_Set_Compare(char compare_to, char op, const char *value, const char *param);
bool Ram_Search_Compare_Valid(void);
void Ram_Search_Set_Format(char type, char size, bool misaligned);
char Ram_Search_Type(void);
char Ram_Search_Size(void);
bool Ram_Search_Misaligned(void);
char Ram_Search_Compare_To(void);
char Ram_Search_Operator(void);
bool Ram_Search_Search(bool *ran_out);
void Ram_Search_Reset(void);
void Ram_Search_Reset_All(void);
void Ram_Search_Clear_Changes(void);
int Ram_Search_Undo_Type(void);	// 1 undo, 2 redo, -1 redo (no undo after it), 0 nothing
void Ram_Search_Undo(void);
void Ram_Search_Eliminate(const std::vector<int> &items);
void Ram_Search_Open(void);
int Ram_Search_Frame(bool autosearch, bool auto_retry);

#endif
