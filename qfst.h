/*
** qfst.h -- The QFS-T core library: constants, structures, and functions
**
** CSC310 Operating Systems -- QFS-T (QFS version 2) starter code
**
** Every program in this project is built from its own .c file plus
** qfst.c, the shared library declared here. The library does all the
** real file-system work (opening an image, following chains, allocating
** blocks, adding, deleting, and undeleting files), so each program is
** mostly argument handling and output, and the FUSE driver uses exactly
** the same code as the command-line programs.
**
** The design in one paragraph: qfst_open() reads the superblock and the
** WHOLE file allocation table into memory. All operations look up and
** change the in-memory copy. qfst_sync() writes the FAT and superblock
** back, and qfst_close() calls it. The FAT is small (at most 240 blocks,
** about 120 KiB) and is consulted for every chain step, so keeping it in
** memory is both simpler and much faster than seeking to each entry.
**
** WHAT'S PROVIDED AND WHAT YOU WRITE: every function declared here is
** implemented in qfst.c except five, which are marked "TODO" below and
** in qfst.c: qfst_chain, qfst_read_data, qfst_add, qfst_delete, and
** qfst_undelete. Until you write them they return -ENOSYS ("not
** implemented yet").
**
** Error handling: functions return 0 (or a count) on success and a
** NEGATIVE errno value on failure, e.g. -ENOENT for "no such file" or
** -ENOSPC for "no room". That is the convention FUSE uses, so the FUSE
** driver can return these values directly; the command-line programs turn
** them into messages with qfst_strerror(rc).
*/

#ifndef QFST_H
#define QFST_H

#include <stdio.h>
#include <stdint.h>

/* ------------------------------------------------------------------ */
/* Constants from the QFS-T specification                              */
/* ------------------------------------------------------------------ */

#define QFST_MAGIC          0x51      /* fs_type ('Q'), same as v1        */
#define QFST_VERSION        2         /* QFS-T is format version 2        */

#define QFST_DIR_OFFSET     32        /* directory follows the superblock */
#define QFST_NUM_ENTRIES    255       /* entries in the directory         */
#define QFST_FAT_OFFSET     8192      /* the FAT starts here              */
#define QFST_MAX_IMAGE      125829120L /* 120 MiB                         */

/* FAT entry values */
#define QFST_FAT_FREE       0x0000    /* block is free                    */
#define QFST_FAT_RESERVED   0xFFFE    /* entry 0: block 0 is never used   */
#define QFST_FAT_END        0xFFFF    /* last block of a file             */

/* First byte of a directory entry's filename */
#define QFST_ENTRY_UNUSED   0x00      /* never used                       */
#define QFST_ENTRY_DELETED  0xE5      /* deleted (rest of entry kept)     */

#define QFST_NO_BLOCK       0xFFFF    /* starting_block of an empty file  */
#define QFST_MAX_NAME       22        /* longest file name                */
#define QFST_MAX_LABEL      14        /* longest volume label             */
#define QFST_DEFAULT_PERMS  0x17      /* owner rw, group r, world r       */

/* ------------------------------------------------------------------ */
/* On-disk structures (packed: no padding between fields)              */
/* ------------------------------------------------------------------ */

#pragma pack(push, 1)

typedef struct {
    uint8_t  fs_type;              /* 0x51                                */
    uint16_t total_blocks;         /* N: data blocks, including block 0   */
    uint16_t available_blocks;     /* free data blocks                    */
    uint16_t bytes_per_block;      /* B: 512, 1024, or 2048               */
    uint8_t  total_direntries;     /* always 255                          */
    uint8_t  available_direntries; /* never-used + deleted entries        */
    uint8_t  version;              /* 2                                   */
    uint16_t fat_blocks;           /* F: size of the FAT in blocks        */
    uint8_t  reserved[5];          /* all 0                               */
    char     label[15];            /* volume label, NUL-terminated        */
} qfst_superblock;

typedef struct {
    char     filename[23];         /* 0x00 unused, 0xE5 deleted, or name  */
    uint8_t  permissions;          /* permission bits, as in version 1    */
    uint8_t  owner_id;
    uint8_t  group_id;
    uint16_t starting_block;       /* first block, or 0xFFFF if empty     */
    uint32_t file_size;            /* bytes                               */
} qfst_direntry;

#pragma pack(pop)

_Static_assert(sizeof(qfst_superblock) == 32, "superblock must be 32 bytes");
_Static_assert(sizeof(qfst_direntry) == 32, "direntry must be 32 bytes");

/* ------------------------------------------------------------------ */
/* An open image                                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    FILE            *fp;           /* the image file                      */
    int              writable;     /* opened with "rb+" rather than "rb"  */
    qfst_superblock  sb;           /* in-memory copy of the superblock    */
    uint16_t        *fat;          /* in-memory copy of the whole FAT     */
    uint32_t         fat_entries;  /* F * B / 2: entries in the FAT       */
    long             data_offset;  /* D = 8192 + F * B                    */
    int              dirty;        /* FAT or superblock changed in memory */
} qfst;

/* ------------------------------------------------------------------ */
/* Geometry and small helpers                                          */
/* ------------------------------------------------------------------ */

/*
** Compute B, F, and N for an image of `size` bytes (spec, "Block Size,
** FAT Size, and Block Count"). Returns 0, or -EFBIG if the image is over
** 120 MiB, or -EINVAL if it is too small to hold block 0 plus one more.
*/
int qfst_geometry(long size, uint16_t *B, uint16_t *F, uint16_t *N);

/* Number of blocks a file of `size` bytes needs: ceil(size / B). */
uint32_t qfst_blocks_needed(const qfst *fs, uint32_t size);

/* Byte offset of data block b in the image: D + b * B. */
long qfst_block_offset(const qfst *fs, uint16_t b);

/*
** Is `name` a valid QFS-T file name? 1-22 printable ASCII characters
** (0x21-0x7E), no '/'. Returns 1 if valid, 0 if not.
*/
int qfst_name_valid(const char *name);

/*
** Copy an entry's name into `out` (at least 24 bytes) as a C string. A
** deleted entry's first byte (0xE5) is shown as '?'.
*/
void qfst_entry_name(const qfst_direntry *e, char *out);

/* Is this entry in use (not never-used, not deleted)? */
int qfst_entry_in_use(const qfst_direntry *e);

/*
** A message for a negative errno returned by the library. Three codes
** have QFS-specific meanings:
**   -EMEDIUMTYPE       the file isn't a QFS image (wrong magic number)
**   -EPROTONOSUPPORT   it's a QFS image, but not version 2
**   -EUCLEAN           the image is damaged ("structure needs cleaning",
**                      the same code Linux's ext4 uses); run check_qfs
** Anything else uses the standard strerror() text.
*/
const char *qfst_strerror(int rc);

/* ------------------------------------------------------------------ */
/* Opening and closing                                                 */
/* ------------------------------------------------------------------ */

/*
** Open an image and load its superblock and FAT. `writable` chooses
** "rb+" or "rb". Checks the magic number, that the version is 2, that the
** block size is legal, and that the FAT fits in the file -- enough that
** the in-memory arrays are safe to use. (check_qfs checks everything
** else.) Prints nothing; returns a negative errno on failure.
*/
int qfst_open(qfst *fs, const char *path, int writable);

/* Write the FAT and superblock back if they changed. */
int qfst_sync(qfst *fs);

/* qfst_sync(), then free memory and close the file. */
int qfst_close(qfst *fs);

/* ------------------------------------------------------------------ */
/* Directory entries and blocks                                        */
/* ------------------------------------------------------------------ */

int qfst_read_entry(qfst *fs, int i, qfst_direntry *e);
int qfst_write_entry(qfst *fs, int i, const qfst_direntry *e);

/* Find the IN-USE file called `name`. Returns its index, or -ENOENT. */
int qfst_find(qfst *fs, const char *name, qfst_direntry *e);

/* Read or write `len` bytes (len <= B) at the start of data block b. */
int qfst_read_block(qfst *fs, uint16_t b, uint8_t *buf, uint32_t len);
int qfst_write_block(qfst *fs, uint16_t b, const uint8_t *buf, uint32_t len);

/* TODO: you write this one (in qfst.c). */
/*
** List the blocks of a file's chain. On success *blocks is a malloc'd
** array (free it) of *n block numbers, n = ceil(file_size / B). Returns
** -EUCLEAN if the chain is damaged: a bad block number, a free block, a
** loop, or an end marker in the wrong place.
*/
int qfst_chain(qfst *fs, const qfst_direntry *e, uint16_t **blocks,
               uint32_t *n);

/* ------------------------------------------------------------------ */
/* File operations (spec, "Operations")                                */
/* ------------------------------------------------------------------ */

/* TODO: you write this one (in qfst.c). */
/*
** Read up to `size` bytes of a file, starting `offset` bytes in, into
** buf. Returns the number of bytes read (0 at or past the end of the
** file), or a negative errno.
*/
long qfst_read_data(qfst *fs, const qfst_direntry *e, uint32_t offset,
                    uint32_t size, uint8_t *buf);

/* TODO: you write this one (in qfst.c). */
/*
** Add a file called `name` holding `size` bytes from `data`, with the
** given permission bits. Returns the entry index, or -EINVAL (bad name),
** -EEXIST, -ENOSPC (no free entry or not enough free blocks).
*/
int qfst_add(qfst *fs, const char *name, const uint8_t *data,
             uint32_t size, uint8_t permissions);

/* TODO: you write this one (in qfst.c). */
/* Delete the in-use file `name`. Returns 0, -ENOENT, or -EUCLEAN. */
int qfst_delete(qfst *fs, const char *name);

/* TODO: you write this one (in qfst.c). */
/*
** Undelete `name` (spec, "Undelete"). Returns the entry index, or
** -EEXIST (a file with that name is in use), -ENOENT (no deleted entry
** matches), or -EBUSY (entries match, but none can be undeleted because
** their blocks are no longer free).
*/
int qfst_undelete(qfst *fs, const char *name);

#endif /* QFST_H */
