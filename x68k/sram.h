#ifndef _WINX68K_SRAM_H
#define _WINX68K_SRAM_H

#include "common.h"

extern	uint8_t	SRAM[0x4000];

void SRAM_Init(void);
void SRAM_Cleanup(void);
void SRAM_VirusCheck(void);

/* The machine read a disk: whatever writes on it from here on may be a
 * program's, and what is there now is what it found. */
void SRAM_Found(void);
/* Keeps what a program set on it in the save directory. 0 when it could not
 * be written, which the next store tries again. */
int SRAM_Store(void);
/* Stores it as the game closes. */
void SRAM_LetGo(void);

void SRAM_UpdateBoot(void);
void SRAM_WriteEnable(int enable);

uint8_t FASTCALL SRAM_Read(uint32_t adr);
void FASTCALL SRAM_Write(uint32_t adr, uint8_t data);
int SRAM_StateAction(StateMem *sm, int load, int data_only);

#endif /* _WINX68K_SRAM_H */
