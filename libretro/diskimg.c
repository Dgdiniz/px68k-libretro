/* The disk images a game is played from, and what the game writes on them.
 *
 * The files the player gave are never written. An image is read whole into
 * memory the first time it is opened, out of its ZIP when it is in one, and
 * the drives and the hard disk controller read and write that copy: dosio's
 * file_* calls come here for a path that ends as a disk image's does. The
 * blocks a game changed go to a file of their own in the save directory,
 * "disks/<hash>-<size>.pxo", about a second after its last write, and are put
 * back over the image the next time it is opened.
 *
 * That file is named after the image's own bytes, so it follows the disk
 * under any name and is never laid over another one. Its form is the journal
 * zipdisk.c keeps of the blocks changed in a ZIP's member ("PXO1", the size
 * of the image, the size of a block, then the index, the length and the bytes
 * of each changed block), written whole and in order, so the same changes are
 * always the same file. An image may grow, a .d88 whose tracks are formatted
 * anew say: its blocks past the end of the player's file are the rest of it. */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "dosio.h"
#include "diskimg.h"

#if defined(USE_LIBRETRO_VFS)
#include <file/file_path.h>
#define make_folder(path) path_mkdir(path)
#elif defined(_WIN32)
#include <direct.h>
#define make_folder(path) _mkdir(path)
#else
#include <sys/stat.h>
#define make_folder(path) mkdir(path, 0755)
#endif

#define DISK_HANDLES     8
#define DISK_BLOCK       4096
#define DISK_MAGIC       0x31584f50UL /* "PXO1" */
/* No floppy format here comes near 8 MiB, and SASI addresses 2^21 sectors of
 * 256 bytes. */
#define DISK_FLOPPY_MAX  ((size_t)8 * 1024 * 1024)
#define DISK_HDF_MAX     ((size_t)512 * 1024 * 1024)
/* What a disk that grows is given at a time. */
#define DISK_GROWTH      ((size_t)256 * 1024)
/* In frames: what was written is stored after a second with no more of it,
 * and every five seconds while a game goes on writing. */
#define DISK_QUIET       60
#define DISK_WAIT        300

struct disk_image
{
   struct disk_image *next;
   uint8_t           *data;        /* the image as the game has it now */
   size_t             size;
   size_t             room;        /* bytes allocated in data */
   size_t             most;        /* bytes it may grow to */
   size_t             given;       /* the size of the player's file */
   unsigned char     *changed;     /* a flag for each block of 'most' */
   int                unstored;    /* changed since the last store */
   int                unreadable;  /* its file of changes is not one we know */
   char               name[64];    /* of its file of changes */
   char               path[MAX_PATH];
};

struct disk_handle
{
   struct disk_image *image;
   size_t             pos;
};

static struct disk_image *disk_images;
static struct disk_handle disk_handles[DISK_HANDLES];
static char               disk_folder[1024];
static int                disk_written;
static unsigned           disk_quiet;
static unsigned           disk_waited;

void diskimg_set_save_directory(const char *path)
{
   const char *sep = "/";
   size_t len      = path ? strlen(path) : 0;

   disk_folder[0] = '\0';
   if (!len || len + sizeof("/disks/") > sizeof(disk_folder))
      return;
   if (path[len - 1] == '/' || path[len - 1] == '\\')
      sep = "";
   snprintf(disk_folder, sizeof(disk_folder), "%s%sdisks", path, sep);
}

int diskimg_is_path(const char *path)
{
   static const char *const endings[] = {
      "xdf", "dim", "hdm", "img", "2hd", "dup", "d88", "88d", "hdf"
   };
   const char *dot = path ? strrchr(path, '.') : NULL;
   size_t i;

   if (!dot || strlen(dot + 1) != 3)
      return 0;
   for (i = 0; i < sizeof(endings) / sizeof(endings[0]); i++)
      if (tolower((unsigned char)dot[1]) == endings[i][0]
            && tolower((unsigned char)dot[2]) == endings[i][1]
            && tolower((unsigned char)dot[3]) == endings[i][2])
         return 1;
   return 0;
}

static size_t blocks_in(size_t bytes)
{
   return (bytes + DISK_BLOCK - 1) / DISK_BLOCK;
}

static int kept_path(const char *name, char *out, size_t size, const char *ending)
{
   int n = snprintf(out, size, "%s/%s%s", disk_folder, name, ending);
   return disk_folder[0] && n > 0 && (size_t)n < size;
}

/* A file of the save directory is written beside the old one and put in its
 * place, so that a write cut short leaves the old one. */
static FILE *begin_file(const char *name)
{
   char path[1200];
   FILE *f;

   if (!kept_path(name, path, sizeof(path), ".new"))
      return NULL;
   if (!(f = fopen(path, "wb")))
   {
      make_folder(disk_folder);
      f = fopen(path, "wb");
   }
   return f;
}

/* 'ok' says whether all of it was written. */
static int end_file(FILE *f, const char *name, int ok)
{
   char path[1200], fresh[1200];

   if (fclose(f) != 0)
      ok = 0;
   if (!kept_path(name, path, sizeof(path), "")
         || !kept_path(name, fresh, sizeof(fresh), ".new"))
      return 0;
   if (ok)
   {
      remove(path);
      ok = rename(fresh, path) == 0;
   }
   if (!ok)
      remove(fresh);
   return ok;
}

/* Makes the image 'size' bytes long, the new ones blank. */
static int grow(struct disk_image *d, size_t size)
{
   if (size > d->most)
      return 0;
   if (size > d->room)
   {
      size_t room   = size + DISK_GROWTH;
      uint8_t *data = (uint8_t*)realloc(d->data, room);
      if (!data)
         return 0;
      memset(data + d->room, 0, room - d->room);
      d->data = data;
      d->room = room;
   }
   if (size > d->size)
      d->size = size;
   return 1;
}

static int put32(FILE *f, uint32_t v)
{
   unsigned char b[4];
   b[0] = (unsigned char)v;
   b[1] = (unsigned char)(v >> 8);
   b[2] = (unsigned char)(v >> 16);
   b[3] = (unsigned char)(v >> 24);
   return fwrite(b, 1, 4, f) == 4;
}

static int get32(FILE *f, uint32_t *v)
{
   unsigned char b[4];
   if (fread(b, 1, 4, f) != 4)
      return 0;
   *v = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
   return 1;
}

/* Reads a file of changes from its first byte to its last: the blocks in the
 * order they are written in, none past the largest such disk, and nothing cut
 * short. Answers how long they leave the image, or 0 for a file that is not
 * so. With 'put' the blocks are laid over the image, which has room for them. */
static size_t read_changes(FILE *f, struct disk_image *d, int put)
{
   uint8_t block[DISK_BLOCK];
   uint32_t magic, given, length, index, bytes;
   size_t next = 0, size = d->size;
   int c;

   rewind(f);
   if (!get32(f, &magic) || !get32(f, &given) || !get32(f, &length)
         || magic != DISK_MAGIC || given != (uint32_t)d->given || length != DISK_BLOCK)
      return 0;
   while ((c = getc(f)) != EOF)
   {
      size_t at;
      ungetc(c, f);
      if (!get32(f, &index) || !get32(f, &bytes)
            || index < next || index >= blocks_in(d->most)
            || !bytes || bytes > DISK_BLOCK || fread(block, 1, bytes, f) != bytes)
         return 0;
      next = (size_t)index + 1;
      at   = (size_t)index * DISK_BLOCK;
      if (at + bytes > size)
         size = at + bytes;
      if (put)
      {
         memcpy(d->data + at, block, bytes);
         d->changed[index] = 1;
      }
   }
   return size;
}

/* Lays the blocks an earlier session changed over the image, all of them or
 * none: a disk half of one session and half of another is one no game wrote.
 * A file that does not read whole is left as it is for the player to keep. */
static void put_changes_back(struct disk_image *d)
{
   char path[1200];
   size_t size;
   FILE *f;

   if (!kept_path(d->name, path, sizeof(path), "") || !(f = fopen(path, "rb")))
      return;
   if ((size = read_changes(f, d, 0)) && grow(d, size))
      read_changes(f, d, 1);
   else
   {
      d->unreadable = 1;
      if (log_cb)
         log_cb(RETRO_LOG_ERROR, "[PX68K] %s is not a file of a disk's changes: "
               "it is left as it is, and nothing written on that disk is kept.\n", path);
   }
   fclose(f);
}

static int store_changes(const struct disk_image *d)
{
   size_t i, count = blocks_in(d->size);
   FILE *f = begin_file(d->name);
   int ok;

   if (!f)
      return 0;
   ok = put32(f, DISK_MAGIC) && put32(f, (uint32_t)d->given) && put32(f, DISK_BLOCK);
   for (i = 0; ok && i < count; i++)
      if (d->changed[i])
      {
         size_t at    = i * DISK_BLOCK;
         size_t bytes = d->size - at < DISK_BLOCK ? d->size - at : DISK_BLOCK;
         ok = put32(f, (uint32_t)i) && put32(f, (uint32_t)bytes)
            && fwrite(d->data + at, 1, bytes, f) == bytes;
      }
   return end_file(f, d->name, ok);
}

/* The file of changes is named after the bytes the player gave (FNV-1a).
 * Disks of the same bytes, two blank ones of a set say, are told apart by the
 * order they are met in. */
static void name_changes(struct disk_image *d)
{
   const struct disk_image *o;
   uint64_t hash = ((uint64_t)0xcbf29ce4UL << 32) | 0x84222325UL;
   uint64_t prime = ((uint64_t)0x100UL << 32) | 0x1b3UL;
   unsigned twin = 1;
   size_t i, len;

   for (i = 0; i < d->size; i++)
      hash = (hash ^ d->data[i]) * prime;
   len = (size_t)snprintf(d->name, sizeof(d->name), "%08lx%08lx-%lu",
         (unsigned long)(hash >> 32), (unsigned long)(hash & 0xffffffffUL),
         (unsigned long)d->given);
   for (o = disk_images; o; o = o->next)
      if (!strncmp(o->name, d->name, len) && (o->name[len] == '.' || o->name[len] == '-'))
         twin++;
   if (twin > 1)
      snprintf(d->name + len, sizeof(d->name) - len, "-%u.pxo", twin);
   else
      snprintf(d->name + len, sizeof(d->name) - len, ".pxo");
}

static void free_image(struct disk_image *d)
{
   free(d->data);
   free(d->changed);
   free(d);
}

static struct disk_image *read_image(const char *path)
{
   struct disk_image *d;
   const char *dot = strrchr(path, '.');
   int64_t size;
   void *f;

   if (strlen(path) >= sizeof(d->path) || !(f = file_open_direct(path)))
      return NULL;
   if (!(d = (struct disk_image*)calloc(1, sizeof(*d))))
   {
      file_close(f);
      return NULL;
   }
   d->most = dot && tolower((unsigned char)dot[1]) == 'h' && tolower((unsigned char)dot[3]) == 'f'
      ? DISK_HDF_MAX : DISK_FLOPPY_MAX;
   file_seek(f, 0, FSEEK_END);
   size = file_tell(f);
   file_seek(f, 0, FSEEK_SET);
   if (size > 0 && (uint64_t)size <= d->most)
   {
      d->size = d->room = d->given = (size_t)size;
      d->data    = (uint8_t*)malloc(d->room);
      d->changed = (unsigned char*)calloc(blocks_in(d->most), 1);
   }
   if (!d->data || !d->changed || file_lread(f, d->data, d->size) != d->size)
   {
      file_close(f);
      free_image(d);
      return NULL;
   }
   file_close(f);
   strcpy(d->path, path);
   name_changes(d);
   put_changes_back(d);
   return d;
}

static struct disk_image *image_at(const char *path)
{
   struct disk_image *d;

   for (d = disk_images; d; d = d->next)
      if (!strcmp(d->path, path))
         return d;
   if ((d = read_image(path)))
   {
      d->next     = disk_images;
      disk_images = d;
   }
   return d;
}

void *diskimg_open(const char *path)
{
   int i;

   for (i = 0; i < DISK_HANDLES; i++)
      if (!disk_handles[i].image)
         break;
   if (i == DISK_HANDLES || !(disk_handles[i].image = image_at(path)))
      return NULL;
   disk_handles[i].pos = 0;
   return &disk_handles[i];
}

int diskimg_owns(const void *handle)
{
   int i;
   for (i = 0; i < DISK_HANDLES; i++)
      if (handle == (const void*)&disk_handles[i])
         return 1;
   return 0;
}

size_t diskimg_seek(void *handle, long pos, int mode)
{
   struct disk_handle *h = (struct disk_handle*)handle;
   long base = 0;

   if (!h->image)
      return (size_t)-1;
   if (mode == FSEEK_CUR)
      base = (long)h->pos;
   else if (mode == FSEEK_END)
      base = (long)h->image->size;
   if (base + pos < 0)
      return (size_t)-1;
   h->pos = (size_t)(base + pos);
   return h->pos;
}

size_t diskimg_read(void *handle, void *data, size_t len)
{
   struct disk_handle *h = (struct disk_handle*)handle;

   if (!h->image || h->pos >= h->image->size)
      return 0;
   if (len > h->image->size - h->pos)
      len = h->image->size - h->pos;
   memcpy(data, h->image->data + h->pos, len);
   h->pos += len;
   return len;
}

size_t diskimg_write(void *handle, const void *data, size_t len)
{
   struct disk_handle *h = (struct disk_handle*)handle;
   struct disk_image *d  = h->image;
   const uint8_t *from   = (const uint8_t*)data;
   size_t at, end;

   if (!d || !len || len > d->most || h->pos > d->most - len)
      return 0;
   end = h->pos + len;
   /* The blocks between the old end and the new one are the image's too. */
   if (end > d->size)
   {
      size_t i = d->size / DISK_BLOCK;
      if (!grow(d, end))
         return 0;
      for (; i < blocks_in(end); i++)
         d->changed[i] = 1;
      d->unstored = 1;
   }
   /* A drive hands over its whole disk: only the blocks whose bytes are not
    * the same changed. */
   for (at = h->pos; at < end; )
   {
      size_t stop = (at / DISK_BLOCK + 1) * DISK_BLOCK;
      if (stop > end)
         stop = end;
      if (memcmp(d->data + at, from, stop - at))
      {
         memcpy(d->data + at, from, stop - at);
         d->changed[at / DISK_BLOCK] = 1;
         d->unstored = 1;
      }
      from += stop - at;
      at    = stop;
   }
   if (d->unstored)
      diskimg_touch();
   h->pos = end;
   return len;
}

int64_t diskimg_tell(void *handle)
{
   return (int64_t)((struct disk_handle*)handle)->pos;
}

void diskimg_close(void *handle)
{
   ((struct disk_handle*)handle)->image = NULL;
}

void diskimg_touch(void)
{
   disk_written = 1;
   disk_quiet   = 0;
}

int diskimg_due(void)
{
   if (!disk_written)
      return 0;
   disk_quiet++;
   disk_waited++;
   return disk_quiet >= DISK_QUIET || disk_waited >= DISK_WAIT;
}

int diskimg_store(void)
{
   struct disk_image *d;
   int ok = 1;

   disk_written = 0;
   disk_quiet   = 0;
   disk_waited  = 0;
   for (d = disk_images; d; d = d->next)
   {
      if (!d->unstored || d->unreadable)
         continue;
      if (store_changes(d))
         d->unstored = 0;
      else
         ok = 0;
   }
   return ok;
}

int diskimg_read_kept(const char *name, void *data, size_t size)
{
   char path[1200];
   FILE *f;
   int ok;

   if (!kept_path(name, path, sizeof(path), "") || !(f = fopen(path, "rb")))
      return 0;
   ok = fread(data, 1, size, f) == size && getc(f) == EOF;
   fclose(f);
   if (!ok && log_cb)
      log_cb(RETRO_LOG_ERROR, "[PX68K] %s is not of the size it should have: "
            "it is left as it is, and nothing is kept in its place.\n", path);
   return ok ? 1 : -1;
}

int diskimg_write_kept(const char *name, const void *data, size_t size)
{
   FILE *f = begin_file(name);
   return f && end_file(f, name, fwrite(data, 1, size, f) == size);
}

void diskimg_reset(void)
{
   int i;

   diskimg_store();
   for (i = 0; i < DISK_HANDLES; i++)
      disk_handles[i].image = NULL;
   while (disk_images)
   {
      struct disk_image *next = disk_images->next;
      free_image(disk_images);
      disk_images = next;
   }
}
