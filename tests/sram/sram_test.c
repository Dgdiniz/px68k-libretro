/* Tests for x68k/sram.c: what of the memory the machine's battery keeps goes
 * to the save directory, when, and how it comes back. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "common.h"
#include "dosio.h"
#include "diskimg.h"
#include "sram.h"

#define SIZE 0x4000

static int failures;
static int log_errors;

#define CHECK(x) do { if (!(x)) { failures++; \
   fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #x); } } while (0)

static void RETRO_CALLCONV log_line(enum retro_log_level level, const char *fmt, ...)
{
   (void)fmt;
   if (level == RETRO_LOG_ERROR)
      log_errors++;
}
retro_log_printf_t log_cb = log_line;

static char tmpdir[256];

static const char *tpath(const char *name)
{
   static char buf[4][600];
   static int which;
   which = (which + 1) & 3;
   snprintf(buf[which], sizeof(buf[which]), "%s/%s", tmpdir, name);
   return buf[which];
}

/* The system folder's own file, which the machine is made from when nothing
 * is kept: 'system_file' names it, or there is none. */
static const char *system_file;
void *file_open_direct(const char *filename) { return fopen(filename, "rb"); }
void *file_open_c(const char *filename) { (void)filename; return system_file ? fopen(system_file, "rb") : NULL; }
void *file_create_c(const char *filename) { (void)filename; return NULL; }
size_t file_seek(void *handle, long pointer, int16_t mode)
{
   if (fseek((FILE*)handle, pointer, mode == FSEEK_END ? SEEK_END : mode == FSEEK_CUR ? SEEK_CUR : SEEK_SET))
      return (size_t)-1;
   return (size_t)ftell((FILE*)handle);
}
size_t file_lread(void *handle, void *data, size_t length) { return fread(data, 1, length, (FILE*)handle); }
size_t file_lwrite(void *handle, void *data, size_t length) { return fwrite(data, 1, length, (FILE*)handle); }
int64_t file_tell(void *handle) { return (int64_t)ftell((FILE*)handle); }
void file_close(void *handle) { fclose((FILE*)handle); }

/* The machine's bus, as far as this memory is on it. */
uint32_t cpu_readmem24(uint32_t adr) { return SRAM_Read(adr); }
uint32_t cpu_readmem24_dword(uint32_t adr)
{
   return (cpu_readmem24(adr) << 24) | (cpu_readmem24(adr + 1) << 16)
        | (cpu_readmem24(adr + 2) << 8) | cpu_readmem24(adr + 3);
}
void cpu_writemem24(uint32_t adr, uint32_t data)
{
   if (adr == 0xe8e00d)
      SRAM_WriteEnable(data == 0x31);
   else
      SRAM_Write(adr, (uint8_t)data);
}
void cpu_writemem24_dword(uint32_t adr, uint32_t data)
{
   int i;
   for (i = 0; i < 4; i++)
      cpu_writemem24(adr + i, (data >> (24 - 8 * i)) & 0xff);
}

/* A savestate holds the memory as the core holds it. */
static uint8_t in_state[SIZE];
int PX68KSS_StateAction(void *sm, int load, int data_only, SFORMAT *sf, const char *name, bool optional)
{
   (void)sm; (void)data_only; (void)sf; (void)name; (void)optional;
   if (load)
      memcpy(SRAM, in_state, SIZE);
   else
      memcpy(in_state, SRAM, SIZE);
   return 1;
}

static void put(uint32_t adr, uint8_t data)
{
   cpu_writemem24(0xe8e00d, 0x31);
   cpu_writemem24(0xed0000 + adr, data);
   cpu_writemem24(0xe8e00d, 0);
}

/* What the ROM does with a blank one, and with one it has set up. */
static void power_on(void)
{
   static const uint8_t mark[8] = { 0x82, 0x77, 0x36, 0x38, 0x30, 0x30, 0x30, 0x57 };
   int i;
   SRAM_Init();
   SRAM_VirusCheck();
   cpu_writemem24(0xe8e00d, 0x31);
   cpu_writemem24_dword(0xed0008, 0x200000);
   cpu_writemem24(0xe8e00d, 0);
   if (cpu_readmem24_dword(0xed0000) != 0x82773638)
      for (i = 0; i < 0x5b; i++)
         if (i < 8 || i > 11)
            put(i, i < 8 ? mark[i] : (uint8_t)(i * 3));
}

/* Runs a frame, as retro_run ends one. Answers whether it stored. */
static int frame(void)
{
   if (!diskimg_due())
      return 0;
   SRAM_Store();
   diskimg_store();
   return 1;
}

static int frames_to_store(void)
{
   int n;
   for (n = 1; n <= 400; n++)
      if (frame())
         return n;
   return 0;
}

static void open_in(const char *folder)
{
   diskimg_set_save_directory(tpath(folder));
   power_on();
}

static void close_game(void)
{
   SRAM_LetGo();
   diskimg_reset();
}

static uint8_t kept[SIZE + 16];
static size_t kept_in(const char *folder)
{
   char path[700];
   FILE *f;
   size_t n;
   snprintf(path, sizeof(path), "%s/disks/sram.dat", tpath(folder));
   if (!(f = fopen(path, "rb")))
      return 0;
   n = fread(kept, 1, sizeof(kept), f);
   fclose(f);
   return n;
}

static void put_kept(const char *folder, const void *data, size_t len)
{
   char path[700], command[800];
   FILE *f;
   snprintf(path, sizeof(path), "%s/disks", tpath(folder));
   snprintf(command, sizeof(command), "mkdir \"%s\"", path);
   CHECK(system(command) == 0);
   strcat(path, "/sram.dat");
   f = fopen(path, "wb");
   CHECK(f && fwrite(data, 1, len, f) == len);
   if (f)
      fclose(f);
}

/* What the ROM sets up, the size of the memory, the counters and Human68k's
 * notes of the SCSI are nobody's settings. */
static void test_nothing_of_the_players(void)
{
   open_in("none");
   CHECK(!frames_to_store());
   SRAM_Found();
   put(0x6f, 0x56);
   put(0x70, 0x0f);
   put(0x71, 0x00);
   put(8, 0);
   put(0x20, (uint8_t)cpu_readmem24(0xed0020));
   CHECK(!frames_to_store());
   SRAM_UpdateBoot();
   CHECK(!frames_to_store());
   close_game();
   CHECK(!kept_in("none"));
}

static void test_a_setting_is_kept(void)
{
   uint8_t was;

   open_in("set");
   SRAM_Found();
   was = (uint8_t)cpu_readmem24(0xed001d);
   put(0x1d, (uint8_t)~was);
   CHECK(frames_to_store() == 60);
   CHECK(kept_in("set") == SIZE);
   CHECK(kept[0] == 0x82 && kept[1] == 0x77 && kept[7] == 0x57);
   CHECK(kept[0x1c] == 0x1c * 3 && kept[0x1d] == (uint8_t)~was && kept[0x1e] == 0x1e * 3);
   CHECK(!frames_to_store());
   close_game();

   /* It is there from the start of the next session, and is set anew. */
   open_in("set");
   CHECK(cpu_readmem24(0xed001d) == (uint8_t)~was && cpu_readmem24(0xed0000) == 0x82);
   put(0x1d, 0x55);
   close_game();
   CHECK(kept_in("set") == SIZE && kept[0x1d] == 0x55);

   /* Set back to what the ROM gave it, that is what is kept, in a later
    * session and in the same one. */
   open_in("set");
   SRAM_Found();
   put(0x1d, was);
   CHECK(frames_to_store() == 60);
   CHECK(kept_in("set") == SIZE && kept[0x1d] == was);
   put(0x1d, 0x55);
   CHECK(frames_to_store() == 60 && kept_in("set") == SIZE && kept[0x1d] == 0x55);
   close_game();

   /* The far end of it, which programs use too. */
   open_in("set");
   put(0x3fff, 0x12);
   put(0x0100, 0x34);
   close_game();
   CHECK(kept_in("set") == SIZE && kept[0x3fff] == 0x12 && kept[0x3ffe] == 0xff && kept[0x100] == 0x34);
   open_in("set");
   CHECK(cpu_readmem24(0xed3fff) == 0x12 && cpu_readmem24(0xed0100) == 0x34);
   close_game();
}

/* A setting changed and put back within the second is no change. */
static void test_put_back_at_once(void)
{
   uint8_t was;
   open_in("back");
   SRAM_Found();
   was = (uint8_t)cpu_readmem24(0xed0014);
   put(0x14, (uint8_t)(was + 1));
   put(0x14, was);
   CHECK(frames_to_store() == 60);
   close_game();
   CHECK(!kept_in("back"));
}

/* The system folder's file is where the machine comes from when nothing is
 * kept, and is no setting of this game's. */
static void test_the_system_folders(void)
{
   static uint8_t theirs[SIZE];
   FILE *f = fopen(tpath("system.dat"), "wb");
   memset(theirs, 0xff, sizeof(theirs));
   memcpy(theirs, "\x82\x77\x36\x38\x30\x30\x30\x57", 8);
   theirs[0x1d] = 0x10;
   CHECK(f && fwrite(theirs, 1, SIZE, f) == SIZE);
   fclose(f);

   system_file = tpath("system.dat");
   open_in("theirs");
   CHECK(cpu_readmem24(0xed001d) == 0x10);
   SRAM_Found();
   close_game();
   CHECK(!kept_in("theirs"));
   open_in("theirs");
   SRAM_Found();
   put(0x1d, 0x11);
   close_game();
   CHECK(kept_in("theirs") == SIZE && kept[0x1d] == 0x11);
   open_in("theirs");
   CHECK(cpu_readmem24(0xed001d) == 0x11);
   close_game();
   system_file = NULL;
}

static void test_a_file_not_ours(void)
{
   static uint8_t other[SIZE + 1];
   size_t sizes[2] = { SIZE - 1, SIZE + 1 };
   static const char *const folders[2] = { "short", "long" };
   int i;

   memset(other, 0x42, sizeof(other));
   for (i = 0; i < 2; i++)
   {
      put_kept(folders[i], other, sizes[i]);
      log_errors = 0;
      open_in(folders[i]);
      CHECK(log_errors == 1);
      CHECK(cpu_readmem24(0xed0000) == 0x82 && cpu_readmem24(0xed0100) == 0xff);
      SRAM_Found();
      put(0x1d, 0x77);
      frames_to_store();
      close_game();
      CHECK(kept_in(folders[i]) == sizes[i] && !memcmp(kept, other, sizes[i]));
   }
}

static void infect(void)
{
   cpu_writemem24(0xe8e00d, 0x31);
   cpu_writemem24_dword(0xed3f60, 0x60000002);
   cpu_writemem24_dword(0xed0010, 0x00ed3f60);
   cpu_writemem24(0xe8e00d, 0);
}

/* A virus is never kept, and a reset takes it off without taking off what
 * the player had set. */
static void test_a_virus(void)
{
   static uint8_t before[SIZE];

   open_in("virus");
   SRAM_Found();
   infect();
   frames_to_store();
   SRAM_VirusCheck();
   CHECK(cpu_readmem24(0xed0000) == 0x82 && cpu_readmem24(0xed3f60) == 0xff);
   infect();
   close_game();
   CHECK(!kept_in("virus"));

   open_in("virus");
   SRAM_Found();
   put(0x1d, 0x21);
   close_game();
   CHECK(kept_in("virus") == SIZE && kept[0x1d] == 0x21);
   memcpy(before, kept, SIZE);
   open_in("virus");
   infect();
   close_game();
   CHECK(kept_in("virus") == SIZE && !memcmp(kept, before, SIZE));
   open_in("virus");
   infect();
   SRAM_VirusCheck();
   CHECK(cpu_readmem24(0xed001d) == 0x21 && cpu_readmem24(0xed3f60) == 0xff);
   close_game();
   CHECK(!memcmp(kept, before, SIZE));

   /* One that came with a file, or with a state, is wiped. */
   memset(before, 0xff, SIZE);
   memcpy(before, "\x82\x77\x36\x38\x30\x30\x30\x57", 8);
   memcpy(before + 0x10, "\x00\xed\x3f\x60", 4);
   memcpy(before + 0x3f60, "\x60\x00\x00\x02", 4);
   put_kept("came", before, SIZE);
   open_in("came");
   CHECK(cpu_readmem24(0xed3f60) == 0xff && cpu_readmem24(0xed001d) == 0x1d * 3);
   close_game();
   CHECK(kept_in("came") == SIZE && kept[0x3f60] == 0xff && kept[0x1d] == 0x1d * 3);
}

/* A state brings the memory of its own moment: that alone keeps nothing, and
 * what changes after it is kept with it, even before a disk is read. */
static void test_a_state(void)
{
   open_in("state");
   SRAM_Found();
   put(0x15, 0x99);
   SRAM_StateAction(NULL, 0, 0);
   SRAM_LetGo();
   diskimg_reset();

   open_in("other");
   SRAM_StateAction(NULL, 1, 0);
   CHECK(cpu_readmem24(0xed0015) == 0x99);
   CHECK(!frames_to_store());
   put(0x16, 0x98);
   SRAM_Found();
   close_game();
   CHECK(kept_in("other") == SIZE && kept[0x15] == 0x99 && kept[0x16] == 0x98);

   /* One of a machine that has not set it up is not what was found. */
   diskimg_set_save_directory(tpath("early"));
   SRAM_Init();
   SRAM_StateAction(NULL, 0, 0);
   SRAM_StateAction(NULL, 1, 0);
   put(0x20, 1);
   CHECK(!frames_to_store());
   close_game();
   CHECK(!kept_in("early"));
}

static void test_no_folder(void)
{
   diskimg_set_save_directory(NULL);
   power_on();
   SRAM_Found();
   put(0x1d, 0x31);
   CHECK(!SRAM_Store());
   close_game();
   /* A game closed before its first frame, after another one. */
   open_in("closed");
   SRAM_Found();
   close_game();
   memset(SRAM, 0, SIZE);
   close_game();
   CHECK(!kept_in("closed"));
}

int main(int argc, char **argv)
{
   static const char *const folders[] = {
      "none", "set", "back", "theirs", "short", "long", "virus", "came", "state", "other", "early", "closed"
   };
   unsigned i;

   snprintf(tmpdir, sizeof(tmpdir), "%s", argc > 1 ? argv[1] : ".");
   for (i = 0; i < sizeof(folders) / sizeof(folders[0]); i++)
   {
      char command[700];
      snprintf(command, sizeof(command), "mkdir \"%s\"", tpath(folders[i]));
      CHECK(system(command) == 0);
   }
   test_nothing_of_the_players();
   test_a_setting_is_kept();
   test_put_back_at_once();
   test_the_system_folders();
   test_a_file_not_ours();
   test_a_virus();
   test_a_state();
   test_no_folder();
   if (failures)
   {
      fprintf(stderr, "sram_test: %d failure(s)\n", failures);
      return 1;
   }
   printf("sram_test: all checks passed\n");
   return 0;
}
