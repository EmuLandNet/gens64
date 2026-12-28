/* gens64: Paprium, low level (paprium_lm.c): the cart's chip as the Little-Man Firmware runs it. Called by
   paprium.c only (since 28.12 the only emulation of the chip). */
#ifndef GENS64_PAPRIUM_LM_H
#define GENS64_PAPRIUM_LM_H

struct STARSCREAM_PROGRAMREGION;

/* a Paprium ROM was loaded: the next reset is a power-on */
void LM_Detect(void);
/* a hard reset: the next reset is a power-on */
void LM_Power_Next(void);
int LM_Power_Pending(void);
/* every reset (at a power-on: the firmware loaded, if it is to be used); 1 = the firmware runs */
int LM_Reset(void);
int LM_Active(void);
void LM_Install(void **rb, void **rw, void **wb, void **ww);
int LM_Fetch(struct STARSCREAM_PROGRAMREGION *f);
unsigned int LM_DMA_Word(unsigned int a);
void LM_Frame(void);
void LM_Mix(int **buf, int length, int vol);	/* vol: 256 = as made */
void LM_Close(void);
int LM_State_Size(void);
void LM_Save(unsigned char *data);
void LM_Load(const unsigned char *data);

#endif
