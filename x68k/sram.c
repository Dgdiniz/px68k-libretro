/*
 *  SRAM.C - SRAM (16kb)
 *
 * The battery of the machine keeps this memory, and with it what the player
 * sets with Human68k's SWITCH.X: where the machine starts from, how fast a
 * key repeats, the colours of the text. The frontend's save directory keeps
 * it: the 16 KB as the machine has them are written to "disks/sram.dat",
 * beside what the machine writes on its disks (libretro/diskimg.c), about a
 * second after a setting changes, and read again as the machine is made.
 *
 * A machine sets this memory up by itself when it finds it blank. That is no
 * setting of the player's, and neither is what a program finds there: one is
 * known by not being what was there as the first disk was read.
 */

#include	"common.h"
#include	"../libretro/diskimg.h"
#include	"../libretro/dosio.h"
#include	"prop.h"
#include	"winx68k.h"
#include	"sysport.h"
#include	"x68kmemory.h"
#include	"sram.h"

#define SRAM_KEPT "sram.dat"

/* The bytes of each word are held turned round on a little-endian host. */
#ifndef MSB_FIRST
#define SRAM_AT(adr) ((adr) ^ 1)
#else
#define SRAM_AT(adr) (adr)
#endif

static int write_enabled = 0;
uint8_t	SRAM[0x4000];

static uint8_t known[0x4000];	/* as it was found, or as it was last kept */
static int     is_known;
static int     is_foreign;	/* the file kept is not one of ours */

static uint32_t dword_at(const uint8_t *mem, uint32_t adr)
{
	return ((uint32_t)mem[SRAM_AT(adr)] << 24) | ((uint32_t)mem[SRAM_AT(adr + 1)] << 16)
	     | ((uint32_t)mem[SRAM_AT(adr + 2)] << 8) | mem[SRAM_AT(adr + 3)];
}

/* The mark the ROM leaves on one it has set up: "X68000W", its first letter a
 * character of two bytes. */
static int is_set_up(const uint8_t *mem)
{
	return dword_at(mem, 0) == 0x82773638UL && dword_at(mem, 4) == 0x30303057UL;
}

/* A boot-sector virus (Genocide) is resident in it. */
static int has_virus(const uint8_t *mem)
{
	return dword_at(mem, 0x3f60) == 0x60000002UL && dword_at(mem, 0x10) == 0x00ed3f60UL;
}

/* Not the player's: how much memory there is, which is an option of the core,
 * how long the machine was on and how often it was turned on, and what
 * Human68k notes of the SCSI it looked for. */
static int is_setting(uint32_t adr)
{
	return !(adr >= 0x08 && adr < 0x0c)
	    && !(adr >= 0x40 && adr < 0x48)
	    && !(adr >= 0x6f && adr < 0x72);
}

int SRAM_StateAction(StateMem *sm, int load, int data_only)
{
	SFORMAT StateRegs[] = 
	{
		SFARRAYN(SRAM, 0x4000, "MEM_SRAM"),
		SFVAR(write_enabled),

		SFEND
	};

	int ret = PX68KSS_StateAction(sm, load, data_only, StateRegs, "X68K_SRAM", false);

	/* A state may bring a machine that runs before this one read a disk. */
	if (load && is_set_up(SRAM))
		SRAM_Found();

	return ret;
}

void SRAM_Found(void)
{
	if (!is_known)
	{
		memcpy(known, SRAM, sizeof(known));
		is_known = 1;
	}
}

int SRAM_Store(void)
{
	uint8_t bytes[0x4000];
	uint32_t adr;
	int changed = 0;

	if (!is_known || is_foreign || has_virus(SRAM))
		return 1;
	for (adr = 0; adr < sizeof(bytes); adr++)
	{
		bytes[adr] = SRAM[SRAM_AT(adr)];
		if (bytes[adr] != known[SRAM_AT(adr)] && is_setting(adr))
			changed = 1;
	}
	if (!changed)
		return 1;
	if (!diskimg_write_kept(SRAM_KEPT, bytes, sizeof(bytes)))
		return 0;
	memcpy(known, SRAM, sizeof(known));
	return 1;
}

void SRAM_LetGo(void)
{
	SRAM_Store();
	is_known = 0;
}

void SRAM_VirusCheck(void)
{
	if (has_virus(SRAM))
	{
		/* Give the machine back what it had before the virus, or wipe the
		 * SRAM so that the IPL rebuilds the default settings.
		 * The previous SRAM_Cleanup(); SRAM_Init(); only saved the infected
		 * SRAM and read it back, so nothing was removed. */
		if (is_known && !has_virus(known))
			memcpy(SRAM, known, sizeof(SRAM));
		else
			memset(SRAM, 0xFF, sizeof(SRAM));
	}
}

void SRAM_WriteEnable(int enable)
{
	if (write_enabled != enable)
	{
		log_cb(RETRO_LOG_DEBUG, "sram write enable = %d\n", enable);
		write_enabled = enable;
	}
}

void SRAM_Init(void)
{
	int i, kept;
	void *fp = NULL;

	write_enabled = 0;

	kept = diskimg_read_kept(SRAM_KEPT, SRAM, sizeof(SRAM));
	if (kept != 1)
	{
		for (i=0; i<0x4000; i++)
			SRAM[i] = 0xFF;
		if ((fp = file_open_c("sram.dat")))
		{
			file_lread(fp, SRAM, 0x4000);
			file_close(fp);
		}
	}

#ifndef MSB_FIRST
	if (kept == 1 || fp)
		for (i=0; i<0x4000; i+=2)
		{
			uint8_t tmp = SRAM[i];
			SRAM[i]     = SRAM[i+1];
			SRAM[i+1]   = tmp;
		}
#endif

	is_known   = 0;
	is_foreign = kept < 0;
	if (kept == 1)
		SRAM_Found();
}

void SRAM_Cleanup(void)
{
   int i;
   void *fp;

   for (i=0; i<0x4000; i+=2)
   {
      uint8_t tmp = SRAM[i];
      SRAM[i]     = SRAM[i+1];
      SRAM[i+1]   = tmp;
   }

   if (!(fp = file_open_c("sram.dat")))
      if (!(fp = file_create_c("sram.dat")))
         return;

   file_lwrite(fp, SRAM, 0x4000);
   file_close(fp);
}

uint8_t FASTCALL SRAM_Read(uint32_t adr)
{
	adr &= 0xffff;
	adr ^= 1;
	if (adr<0x4000)
		return SRAM[adr];
	return 0xff;
}


void FASTCALL SRAM_Write(uint32_t adr, uint8_t data)
{
	if ( write_enabled && (adr < 0xed4000) )
	{
		adr       &= 0xffff;
		if (is_known && SRAM[SRAM_AT(adr)] != data && is_setting(adr))
			diskimg_touch();
		SRAM[SRAM_AT(adr)] = data;
	}
}

void FASTCALL SRAM_UpdateBoot(void)
{
	cpu_writemem24(0xe8e00d, 0x31); /* SRAM write permission */
	cpu_writemem24_dword(0xed0040, cpu_readmem24_dword(0xed0040) + 1); /* Estimated operation time(min.) */
	cpu_writemem24_dword(0xed0044, cpu_readmem24_dword(0xed0044) + 1); /* Estimated booting times */
	cpu_writemem24(0xe8e00d, 0x00);
}
