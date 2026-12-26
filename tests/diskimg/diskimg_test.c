/* Tests for libretro/diskimg.c: the images the drives and the hard disk
 * controller read and write, and the file of changes each one gets. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "common.h"
#include "dosio.h"
#include "diskimg.h"

#define FLOPPY 1261568
#define BLOCK  4096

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

/* The file layer under test's own reads of the player's files. */
void *file_open_direct(const char *filename) { return fopen(filename, "rb"); }
size_t file_seek(void *handle, long pointer, int16_t mode)
{
   if (fseek((FILE*)handle, pointer, mode == FSEEK_END ? SEEK_END : mode == FSEEK_CUR ? SEEK_CUR : SEEK_SET))
      return (size_t)-1;
   return (size_t)ftell((FILE*)handle);
}
size_t file_lread(void *handle, void *data, size_t length) { return fread(data, 1, length, (FILE*)handle); }
int64_t file_tell(void *handle) { return (int64_t)ftell((FILE*)handle); }
void file_close(void *handle) { fclose((FILE*)handle); }

static char tmpdir[256];

static const char *tpath(const char *name)
{
   static char buf[4][600];
   static int which;
   which = (which + 1) & 3;
   snprintf(buf[which], sizeof(buf[which]), "%s/%s", tmpdir, name);
   return buf[which];
}

static uint8_t *pattern(size_t len, unsigned seed)
{
   uint8_t *p = (uint8_t*)malloc(len);
   uint32_t x = seed * 2654435761u + 1;
   size_t i;
   for (i = 0; i < len; i++)
   {
      x    = x * 1103515245u + 12345u;
      p[i] = (uint8_t)(x >> 24);
   }
   return p;
}

static void put_file(const char *path, const void *data, size_t len)
{
   FILE *f = fopen(path, "wb");
   CHECK(f && fwrite(data, 1, len, f) == len);
   if (f)
      fclose(f);
}

static uint8_t *get_file(const char *path, size_t *len)
{
   FILE *f = fopen(path, "rb");
   uint8_t *p;
   *len = 0;
   if (!f)
      return NULL;
   fseek(f, 0, SEEK_END);
   *len = (size_t)ftell(f);
   fseek(f, 0, SEEK_SET);
   p = (uint8_t*)malloc(*len + 1);
   CHECK(fread(p, 1, *len, f) == *len);
   fclose(f);
   return p;
}

static int file_is(const char *path, const void *data, size_t len)
{
   size_t got;
   uint8_t *p = get_file(path, &got);
   int same   = p && got == len && !memcmp(p, data, len);
   free(p);
   return same;
}

/* A session of its own over the save folder 'name'. */
static void session(const char *name)
{
   diskimg_reset();
   diskimg_set_save_directory(tpath(name));
}

static int disk_is(const char *path, const void *data, size_t len)
{
   uint8_t *got = (uint8_t*)malloc(len + 16);
   void *h      = diskimg_open(path);
   int same;
   CHECK(h && diskimg_owns(h));
   if (!h)
      return 0;
   CHECK(diskimg_seek(h, 0, FSEEK_END) == len && diskimg_tell(h) == (int64_t)len);
   CHECK(diskimg_seek(h, 0, FSEEK_SET) == 0);
   same = diskimg_read(h, got, len + 16) == len && !memcmp(got, data, len);
   diskimg_close(h);
   free(got);
   return same;
}

static void write_at(const char *path, long pos, const void *data, size_t len)
{
   void *h = diskimg_open(path);
   CHECK(h && diskimg_seek(h, pos, FSEEK_SET) == (size_t)pos);
   CHECK(diskimg_write(h, data, len) == len);
   diskimg_close(h);
}

/* The one file of changes in a save folder whose name ends so, by asking for
 * the name the image's bytes give. */
static const char *changes_of(const char *folder, const uint8_t *data, size_t len, const char *twin)
{
   static char name[600];
   uint64_t hash = ((uint64_t)0xcbf29ce4UL << 32) | 0x84222325UL;
   size_t i;
   for (i = 0; i < len; i++)
      hash = (hash ^ data[i]) * (((uint64_t)0x100UL << 32) | 0x1b3UL);
   snprintf(name, sizeof(name), "%s/%s/disks/%08lx%08lx-%lu%s.pxo", tmpdir, folder,
         (unsigned long)(hash >> 32), (unsigned long)(hash & 0xffffffffUL), (unsigned long)len, twin);
   return name;
}

static void test_endings(void)
{
   CHECK(diskimg_is_path("/rl/game/Game (Disk 1).dim"));
   CHECK(diskimg_is_path("a.XDF") && diskimg_is_path("a.hdm") && diskimg_is_path("a.D88"));
   CHECK(diskimg_is_path("zip://@0/sub/system.hdf"));
   CHECK(!diskimg_is_path("iplrom.dat") && !diskimg_is_path("set.zip") && !diskimg_is_path("set.m3u"));
   CHECK(!diskimg_is_path("") && !diskimg_is_path(NULL) && !diskimg_is_path("dim") && !diskimg_is_path("a.dimm"));
}

static void test_changes_are_kept_apart(void)
{
   uint8_t *disk = pattern(FLOPPY, 1), *now = pattern(FLOPPY, 1), *first, *again;
   uint8_t sector[1024];
   size_t len, len_again;

   memset(sector, 0x5a, sizeof(sector));
   put_file(tpath("game.xdf"), disk, FLOPPY);

   session("one");
   CHECK(disk_is(tpath("game.xdf"), disk, FLOPPY));
   /* A disk handed over whole, with nothing changed, leaves no file. */
   write_at(tpath("game.xdf"), 0, disk, FLOPPY);
   CHECK(diskimg_store());
   CHECK(get_file(changes_of("one", disk, FLOPPY, ""), &len) == NULL);

   /* Two sectors of one block, and one across two blocks. */
   memcpy(now + 8192, sector, 1024);
   memcpy(now + 8192 + 1024, sector, 1024);
   memcpy(now + 5 * BLOCK - 100, sector, 1024);
   write_at(tpath("game.xdf"), 0, now, FLOPPY);
   CHECK(disk_is(tpath("game.xdf"), now, FLOPPY));
   CHECK(diskimg_store());
   first = get_file(changes_of("one", disk, FLOPPY, ""), &len);
   CHECK(first && len == 12 + 3 * (8 + BLOCK));
   /* The player's file is as it was. */
   CHECK(file_is(tpath("game.xdf"), disk, FLOPPY));

   /* The next session finds the changes, under another name too. */
   put_file(tpath("renamed.dim"), disk, FLOPPY);
   session("one");
   CHECK(disk_is(tpath("renamed.dim"), now, FLOPPY));
   /* The same changes are the same file, and nothing more is stored. */
   write_at(tpath("renamed.dim"), 0, now, FLOPPY);
   memset(sector, 0xa5, sizeof(sector));
   write_at(tpath("renamed.dim"), 8192, sector, 1);
   memset(sector, 0x5a, sizeof(sector));
   write_at(tpath("renamed.dim"), 8192, sector, 1);
   CHECK(diskimg_store());
   again = get_file(changes_of("one", disk, FLOPPY, ""), &len_again);
   CHECK(again && len_again == len && !memcmp(first, again, len));

   /* A disk of other bytes is not given them. */
   disk[77] ^= 1;
   put_file(tpath("game.xdf"), disk, FLOPPY);
   session("one");
   CHECK(disk_is(tpath("game.xdf"), disk, FLOPPY));
   free(first);
   free(again);
   free(disk);
   free(now);
}

/* A hard disk is read and written a sector at a time. */
static void test_hard_disk(void)
{
   uint8_t *disk = pattern(100 * 256, 2), sector[256], back[512];
   void *h;

   memset(sector, 0xa5, sizeof(sector));
   put_file(tpath("system.hdf"), disk, 100 * 256);
   session("hdd");
   write_at(tpath("system.hdf"), 5 << 8, sector, 256);
   h = diskimg_open(tpath("system.hdf"));
   CHECK(diskimg_seek(h, 5 << 8, FSEEK_SET) == (5 << 8));
   CHECK(diskimg_read(h, back, 256) == 256 && !memcmp(back, sector, 256));
   CHECK(diskimg_read(h, back, 256) == 256 && !memcmp(back, disk + (6 << 8), 256));
   CHECK(diskimg_seek(h, 99 << 8, FSEEK_SET) == (99 << 8));
   CHECK(diskimg_read(h, back, 512) == 256);
   CHECK(diskimg_read(h, back, 512) == 0);
   CHECK(diskimg_seek(h, -1, FSEEK_SET) == (size_t)-1);
   CHECK(diskimg_seek(h, 1, FSEEK_CUR) == (100 << 8) + 1);
   diskimg_close(h);
   CHECK(diskimg_seek(h, 0, FSEEK_SET) == (size_t)-1);
   CHECK(diskimg_read(h, back, 1) == 0 && diskimg_write(h, back, 1) == 0);
   session("hdd");
   memcpy(disk + (5 << 8), sector, 256);
   CHECK(disk_is(tpath("system.hdf"), disk, 100 * 256));
   free(disk);
}

static void test_growth(void)
{
   uint8_t *disk = pattern(10000, 3), *now = (uint8_t*)calloc(700000, 1);
   uint8_t more[3000];

   memset(more, 0x33, sizeof(more));
   put_file(tpath("user.d88"), disk, 10000);
   session("grown");
   memcpy(now, disk, 10000);
   memcpy(now + 10000, more, 3000);
   memcpy(now + 650000, more, 3000);
   write_at(tpath("user.d88"), 10000, more, 3000);
   write_at(tpath("user.d88"), 650000, more, 3000);
   CHECK(disk_is(tpath("user.d88"), now, 653000));
   session("grown");
   CHECK(disk_is(tpath("user.d88"), now, 653000));
   CHECK(file_is(tpath("user.d88"), disk, 10000));
   {
      /* No floppy is larger than the largest there is. */
      void *h = diskimg_open(tpath("user.d88"));
      CHECK(diskimg_seek(h, 8 * 1024 * 1024, FSEEK_SET) == 8 * 1024 * 1024);
      CHECK(diskimg_write(h, more, 1) == 0);
      diskimg_close(h);
   }
   free(disk);
   free(now);
}

/* A file of changes that is refused: the disk is as the player gave it, the
 * log says so once, and what is written on it then leaves the file alone. */
static void check_refused(const char *name, const uint8_t *file, size_t len, const uint8_t *disk, const uint8_t *now)
{
   put_file(name, file, len);
   diskimg_set_save_directory(tpath("cut"));
   log_errors = 0;
   CHECK(disk_is(tpath("cut.xdf"), disk, 3 * BLOCK));
   CHECK(log_errors == 1);
   write_at(tpath("cut.xdf"), 0, now, 3 * BLOCK);
   CHECK(diskimg_store());
   diskimg_reset();
   CHECK(file_is(name, file, len));
}

static void test_files_of_changes_not_ours(void)
{
   uint8_t *disk = pattern(3 * BLOCK, 4), *now = pattern(3 * BLOCK, 4), *file, *other;
   const size_t second = 12 + 8 + BLOCK; /* where the second block of the file begins */
   char name[600];
   size_t len;

   put_file(tpath("cut.xdf"), disk, 3 * BLOCK);
   session("cut");
   memset(now, 1, 10);
   memset(now + 2 * BLOCK, 2, 10);
   write_at(tpath("cut.xdf"), 0, now, 3 * BLOCK);
   diskimg_reset();
   strcpy(name, changes_of("cut", disk, 3 * BLOCK, ""));
   file = get_file(name, &len);
   CHECK(file && len == 12 + 2 * (8 + BLOCK));
   other = (uint8_t*)malloc(len + 1);
   memcpy(other, file, len);
   other[len] = 0;

   /* Cut short, in a block, in what says which block it is, and in its head;
    * and with a byte too many. */
   check_refused(name, file, len - 1, disk, now);
   check_refused(name, file, second + 5, disk, now);
   check_refused(name, file, 7, disk, now);
   check_refused(name, other, len + 1, disk, now);
   /* A block past the largest floppy, one before the one it follows, one with
    * no bytes and one of too many. */
   other[second + 2] = 1;
   check_refused(name, other, len, disk, now);
   other[second + 2] = 0;
   other[second]     = 0;
   check_refused(name, other, len, disk, now);
   other[second]     = 2;
   other[second + 5] = 0;
   check_refused(name, other, len, disk, now);
   other[second + 5] = 0x11;
   check_refused(name, other, len, disk, now);
   other[second + 5] = 0x10;
   /* Another program's, and the changes of a disk of another size. */
   other[0] = 'Q';
   check_refused(name, other, len, disk, now);
   other[0] = file[0];
   other[5] ^= 1;
   check_refused(name, other, len, disk, now);

   /* Whole again, it is read. */
   put_file(name, file, len);
   session("cut");
   log_errors = 0;
   CHECK(disk_is(tpath("cut.xdf"), now, 3 * BLOCK));
   CHECK(!log_errors);
   free(file);
   free(other);
   free(disk);
   free(now);
}

static void test_twins(void)
{
   uint8_t *blank = (uint8_t*)calloc(2 * BLOCK, 1), one[1], two[1];
   uint8_t *first = (uint8_t*)calloc(2 * BLOCK, 1), *second = (uint8_t*)calloc(2 * BLOCK, 1);
   size_t len;
   uint8_t *file;

   one[0] = first[0] = 1;
   two[0] = second[0] = 2;
   put_file(tpath("user a.xdf"), blank, 2 * BLOCK);
   put_file(tpath("user b.xdf"), blank, 2 * BLOCK);
   session("twins");
   CHECK(disk_is(tpath("user a.xdf"), blank, 2 * BLOCK) && disk_is(tpath("user b.xdf"), blank, 2 * BLOCK));
   write_at(tpath("user b.xdf"), 0, two, 1);
   write_at(tpath("user a.xdf"), 0, one, 1);
   CHECK(diskimg_store());
   file = get_file(changes_of("twins", blank, 2 * BLOCK, "-2"), &len);
   CHECK(file && file[20] == 2);
   free(file);
   session("twins");
   CHECK(disk_is(tpath("user a.xdf"), first, 2 * BLOCK) && disk_is(tpath("user b.xdf"), second, 2 * BLOCK));
   free(blank);
   free(first);
   free(second);
}

static int frames_to_store(void)
{
   int frames = 1;
   while (!diskimg_due() && frames < 10000)
      frames++;
   return frames;
}

static void test_when_it_is_stored(void)
{
   uint8_t *disk = pattern(BLOCK, 5), byte[1];
   int frames;

   put_file(tpath("when.xdf"), disk, BLOCK);
   session("when");
   CHECK(disk_is(tpath("when.xdf"), disk, BLOCK));
   for (frames = 0; frames < 1000; frames++)
      CHECK(!diskimg_due());
   byte[0] = (uint8_t)~disk[0];
   write_at(tpath("when.xdf"), 0, byte, 1);
   CHECK(frames_to_store() == 60);
   CHECK(diskimg_store());
   for (frames = 0; frames < 1000; frames++)
      CHECK(!diskimg_due());
   /* A drive says that the game wrote; one that never stops is stored too. */
   for (frames = 1; frames < 10000; frames++)
   {
      diskimg_touch();
      if (diskimg_due())
         break;
   }
   CHECK(frames == 300);
   CHECK(diskimg_store());
   diskimg_touch();
   CHECK(frames_to_store() == 60);
   free(disk);
}

static void test_no_folder(void)
{
   uint8_t *disk = pattern(BLOCK, 6), byte[1];

   put_file(tpath("none.xdf"), disk, BLOCK);
   diskimg_reset();
   diskimg_set_save_directory(NULL);
   byte[0] = disk[0] = (uint8_t)~disk[0];
   write_at(tpath("none.xdf"), 0, byte, 1);
   CHECK(!diskimg_store());
   CHECK(disk_is(tpath("none.xdf"), disk, BLOCK));
   CHECK(diskimg_open(tpath("missing.xdf")) == NULL);
   put_file(tpath("empty.xdf"), disk, 0);
   CHECK(diskimg_open(tpath("empty.xdf")) == NULL);
   free(disk);
}

int main(int argc, char **argv)
{
   int i;
   void *h[9];

   snprintf(tmpdir, sizeof(tmpdir), "%s", argc > 1 ? argv[1] : ".");
   for (i = 0; i < 6; i++)
   {
      static const char *const folders[] = { "one", "hdd", "grown", "cut", "twins", "when" };
      char command[700];
      snprintf(command, sizeof(command), "mkdir \"%s\"", tpath(folders[i]));
      CHECK(system(command) == 0);
   }
   test_endings();
   test_changes_are_kept_apart();
   test_hard_disk();
   test_growth();
   test_files_of_changes_not_ours();
   test_twins();
   test_when_it_is_stored();
   test_no_folder();

   /* As many handles as a drive and a controller ever hold, and no more. */
   for (i = 0; i < 9; i++)
      h[i] = diskimg_open(tpath("when.xdf"));
   CHECK(h[7] && !h[8]);
   CHECK(!diskimg_owns(&h[0]));
   diskimg_reset();
   if (failures)
   {
      fprintf(stderr, "diskimg_test: %d failure(s)\n", failures);
      return 1;
   }
   printf("diskimg_test: all checks passed\n");
   return 0;
}
