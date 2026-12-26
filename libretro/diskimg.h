#ifndef PX68K_DISKIMG_H
#define PX68K_DISKIMG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The floppy and hard disk images a game is played from, held in memory, and
 * what the game writes on them, kept in the save directory: see diskimg.c. */

void diskimg_set_save_directory(const char *path);

/* Told by the ending of its name, a file or a member of a ZIP alike. */
int diskimg_is_path(const char *path);

/* The handles behind dosio's file_* calls for a disk image. */
void *diskimg_open(const char *path);
int diskimg_owns(const void *handle);
size_t diskimg_seek(void *handle, long pos, int mode);
size_t diskimg_read(void *handle, void *data, size_t len);
size_t diskimg_write(void *handle, const void *data, size_t len);
int64_t diskimg_tell(void *handle);
void diskimg_close(void *handle);

/* The game wrote on a disk. */
void diskimg_touch(void);
/* Called once a frame. Not 0 when what was written is due to be stored: the
 * caller has the drives hand over their disks, then calls diskimg_store. */
int diskimg_due(void);
/* Stores what the game changed. 0 when a file could not be written, which the
 * next store tries again. */
int diskimg_store(void);

/* Stores what the game changed and lets go of every image. */
void diskimg_reset(void);

/* A file of the machine's own, kept beside the disks'. Reading answers 1 for
 * one of exactly 'size' bytes, 0 when there is none, and -1 for one of
 * another size, 'data' being of no use then; writing answers 0 when it could
 * not be written. */
int diskimg_read_kept(const char *name, void *data, size_t size);
int diskimg_write_kept(const char *name, const void *data, size_t size);

#ifdef __cplusplus
}
#endif

#endif
