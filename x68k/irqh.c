/*
 *  IRQH.C - IRQ Handler
 */

#include "common.h"
#include "../m68000/m68000.h"
#include "irqh.h"

#if defined (HAVE_CYCLONE)
extern struct Cyclone m68k;
#endif
typedef int32_t  FASTCALL C68K_INT_CALLBACK(int32_t level);

static uint8_t	IRQH_IRQ[8];
static void	*IRQH_CallBack[8];

static uint32_t FASTCALL IRQH_DefaultVector(uint8_t irq);

/* The parts of the machine that ask for an interrupt, by the function that
 * answers it. A state says which by its place here, counted from 1, so a new
 * one goes at the end. */
uint32_t FASTCALL FDC_Int(uint8_t irq);
uint32_t FASTCALL DMA_Int(uint8_t irq);
uint32_t FASTCALL MIDI_Int(uint8_t irq);
uint32_t FASTCALL SCC_Int(uint8_t irq);
uint32_t FASTCALL MFP_IntCallback(uint8_t irq);
uint32_t FASTCALL FDD_Int(uint8_t irq);
uint32_t FASTCALL SASI_Int(uint8_t irq);

static void *const IRQH_Handlers[] = {
	&FDC_Int, &DMA_Int, &MIDI_Int, &SCC_Int, &MFP_IntCallback, &FDD_Int, &SASI_Int
};
#define IRQH_HANDLERS ((int)(sizeof(IRQH_Handlers)/sizeof(IRQH_Handlers[0])))

/* Who asks for each level, in a state that does not say and a machine where
 * nobody has yet: level 1 is the floppy controller's before the others'. */
static const uint8_t IRQH_Usual[8] = { 0, 1, 0, 2, 3, 4, 5, 0 };

int IRQH_StateAction(StateMem *sm, int load, int data_only)
{
	uint8_t asker[8];
	int i, k, ret;
	SFORMAT StateRegs[] = 
	{
		SFARRAY(IRQH_IRQ, 8),
		SFARRAY(asker, 8),

		SFEND
	};

	for (i=0; i<8; i++)
	{
		asker[i] = 0;
		for (k=0; k<IRQH_HANDLERS; k++)
			if ( IRQH_CallBack[i]==IRQH_Handlers[k] ) asker[i] = (uint8_t)(k+1);
		if ( load && !IRQH_CallBack[i] ) asker[i] = IRQH_Usual[i];
	}

	ret = PX68KSS_StateAction(sm, load, data_only, StateRegs, "X68K_IRQH", false);

	/* An interrupt the state brings back is answered by the part that asked
	 * for it, which in a machine that was just turned on has asked for none:
	 * the level had no function to call, and the core stopped. */
	if ( load )
	{
		for (i=1; i<8; i++)
		{
			if ( (asker[i]>=1)&&(asker[i]<=IRQH_HANDLERS) )
				IRQH_CallBack[i] = IRQH_Handlers[asker[i]-1];
			else if ( !IRQH_CallBack[i] )
				IRQH_CallBack[i] = &IRQH_DefaultVector;
		}
	}

	return ret;
}

void IRQH_Init(void)
{
	memset(IRQH_IRQ, 0, 8);
}

static uint32_t FASTCALL IRQH_DefaultVector(uint8_t irq)
{
	IRQH_IRQCallBack(irq);
	return -1;
}


void IRQH_IRQCallBack(uint8_t irq)
{
	int i;
	IRQH_IRQ[irq&7] = 0;

m68000_set_irq_line(0, CLEAR_LINE);

	for (i=7; i>0; i--)
	{
		if (IRQH_IRQ[i])
		{
m68000_set_irq_line(i, HOLD_LINE);
			return;
		}
	}
}

void IRQH_Int(uint8_t irq, void* handler)
{
	int i;
	IRQH_IRQ[irq&7] = 1;
	if (handler==NULL)
		IRQH_CallBack[irq&7] = &IRQH_DefaultVector;
	else
		IRQH_CallBack[irq&7] = handler;
	for (i=7; i>0; i--)
	{
		if (IRQH_IRQ[i])
		{
m68000_set_irq_line(i, HOLD_LINE);
			return;
		}
	}
}

int32_t my_irqh_callback(int32_t level)
{
   int i;
   C68K_INT_CALLBACK *func = IRQH_CallBack[level&7];
   int vect = (func)(level&7);

   for (i=7; i>0; i--)
   {
      if (IRQH_IRQ[i])
      {
m68000_set_irq_line(i, HOLD_LINE);
         break;
      }
   }

   return (int32_t)vect;
}
