/*
** qfst.c -- The QFS-T core library
**
** CSC310 Operating Systems -- Final Project: QFS-T, Fall 2026
**
** Team:    Tyler Smalley (tfsmalley)
**          Alex Pina
**
** Date:    December 11, 2026
**
** Description: The shared QFS-T library: geometry, open/sync/close, chain
**              following, reading, adding, deleting, and undeleting files.
**
** See qfst.h for what each function does. The comments here explain how.
**
** PART 1 (provided, complete): geometry, names, opening and closing an
** image, loading and writing back the FAT, reading and writing directory
** entries and blocks, and finding a file by name.
**
** PART 2 (our work): the five functions at the end of this file --
** qfst_chain, qfst_read_data, qfst_add, qfst_delete, and qfst_undelete.
** Each comment says what the function does and which spec section
** defines it.
** Section names in comments ("spec, Undelete") refer to the QFS-T
** specification.
*/

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "qfst.h"

/* ------------------------------------------------------------------ */
/* Geometry and small helpers                                          */
/* ------------------------------------------------------------------ */

int qfst_geometry(long size, uint16_t *B, uint16_t *F, uint16_t *N)
{
    uint16_t bs;
    if (size <= 31457280L)           /* up to 30 MiB  */
        bs = 512;
    else if (size <= 62914560L)      /* up to 60 MiB  */
        bs = 1024;
    else if (size <= QFST_MAX_IMAGE) /* up to 120 MiB */
        bs = 2048;
    else
        return -EFBIG;

    if (size < QFST_FAT_OFFSET)
        return -EINVAL;

    /*
    ** A = whole blocks after the first 8,192 bytes.
    ** F = ceil(2A / (B + 2)): each data block costs B bytes plus a
    **     2-byte FAT entry, so the FAT's share of the space is 2/(B+2).
    **     (x + d - 1) / d is integer division rounded up.
    ** N = A - F data blocks.
    */
    long A = (size - QFST_FAT_OFFSET) / bs;
    long fat = (2 * A + (bs + 2) - 1) / (bs + 2);
    long n = A - fat;
    if (n < 2)                       /* block 0 plus at least one more */
        return -EINVAL;

    *B = bs;
    *F = (uint16_t)fat;
    *N = (uint16_t)n;
    return 0;
}

uint32_t qfst_blocks_needed(const qfst *fs, uint32_t size)
{
    uint32_t B = fs->sb.bytes_per_block;
    return (size + B - 1) / B;
}

long qfst_block_offset(const qfst *fs, uint16_t b)
{
    return fs->data_offset + (long)b * fs->sb.bytes_per_block;
}

int qfst_name_valid(const char *name)
{
    size_t len = strlen(name);
    if (len < 1 || len > QFST_MAX_NAME)
        return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x21 || c > 0x7E || c == '/')
            return 0;
    }
    return 1;
}

void qfst_entry_name(const qfst_direntry *e, char *out)
{
    memcpy(out, e->filename, sizeof(e->filename));
    out[sizeof(e->filename)] = '\0';    /* in case the entry has no NUL */
    if ((unsigned char)out[0] == QFST_ENTRY_DELETED)
        out[0] = '?';
}

int qfst_entry_in_use(const qfst_direntry *e)
{
    unsigned char first = (unsigned char)e->filename[0];
    return first != QFST_ENTRY_UNUSED && first != QFST_ENTRY_DELETED;
}

const char *qfst_strerror(int rc)
{
    switch (rc) {
    case -EMEDIUMTYPE:
        return "not a QFS image";
    case -EPROTONOSUPPORT:
        return "not a QFS-T (version 2) image";
    case -EUCLEAN:
        return "the image is damaged (run check_qfs)";
    case -ENOSYS:
        return "not implemented";
    default:
        return strerror(-rc);
    }
}

/* ------------------------------------------------------------------ */
/* Opening and closing                                                 */
/* ------------------------------------------------------------------ */

int qfst_open(qfst *fs, const char *path, int writable)
{
    memset(fs, 0, sizeof(*fs));
    fs->writable = writable;
    fs->fp = fopen(path, writable ? "rb+" : "rb");
    if (fs->fp == NULL)
        return -errno;

    /* Find the image size, then read the superblock. */
    if (fseek(fs->fp, 0, SEEK_END) != 0)
        goto io_error;
    long size = ftell(fs->fp);
    if (fseek(fs->fp, 0, SEEK_SET) != 0 ||
        fread(&fs->sb, sizeof(fs->sb), 1, fs->fp) != 1) {
        fclose(fs->fp);
        fs->fp = NULL;
        return -EMEDIUMTYPE;        /* too short to be a QFS image */
    }

    if (fs->sb.fs_type != QFST_MAGIC) {
        fclose(fs->fp);
        fs->fp = NULL;
        return -EMEDIUMTYPE;
    }
    if (fs->sb.version != QFST_VERSION) {
        fclose(fs->fp);
        fs->fp = NULL;
        return -EPROTONOSUPPORT;
    }

    /*
    ** Check just enough that the arrays and offsets below are safe: a
    ** legal block size, a FAT that fits in the file and has an entry for
    ** every block, and a data region that fits in the file. A damaged
    ** image that fails these can't be used at all; check_qfs reports
    ** the details.
    */
    uint32_t B = fs->sb.bytes_per_block;
    uint32_t F = fs->sb.fat_blocks;
    uint32_t N = fs->sb.total_blocks;
    if ((B != 512 && B != 1024 && B != 2048) || F == 0 || N < 2)
        goto damaged;
    fs->fat_entries = F * B / 2;
    fs->data_offset = QFST_FAT_OFFSET + (long)F * B;
    if (N > fs->fat_entries || fs->data_offset + (long)N * B > size)
        goto damaged;

    /*
    ** Load the whole FAT. Entries are little-endian on disk, and the
    ** course VMs are little-endian, so fread() gives the right values.
    */
    fs->fat = malloc((size_t)F * B);
    if (fs->fat == NULL) {
        fclose(fs->fp);
        fs->fp = NULL;
        return -ENOMEM;
    }
    if (fseek(fs->fp, QFST_FAT_OFFSET, SEEK_SET) != 0 ||
        fread(fs->fat, B, F, fs->fp) != F)
        goto io_error;
    return 0;

damaged:
    fclose(fs->fp);
    fs->fp = NULL;
    return -EUCLEAN;
io_error:
    free(fs->fat);
    fs->fat = NULL;
    fclose(fs->fp);
    fs->fp = NULL;
    return -EIO;
}

int qfst_sync(qfst *fs)
{
    if (!fs->dirty || !fs->writable)
        return 0;
    uint32_t B = fs->sb.bytes_per_block;
    uint32_t F = fs->sb.fat_blocks;
    /*
    ** FAT first, then the superblock, then fflush() so the bytes reach
    ** the image file (the kernel) rather than sitting in stdio's buffer.
    */
    if (fseek(fs->fp, QFST_FAT_OFFSET, SEEK_SET) != 0 ||
        fwrite(fs->fat, B, F, fs->fp) != F ||
        fseek(fs->fp, 0, SEEK_SET) != 0 ||
        fwrite(&fs->sb, sizeof(fs->sb), 1, fs->fp) != 1 ||
        fflush(fs->fp) != 0)
        return -EIO;
    fs->dirty = 0;
    return 0;
}

int qfst_close(qfst *fs)
{
    if (fs->fp == NULL)
        return 0;
    int rc = qfst_sync(fs);
    if (fclose(fs->fp) != 0 && rc == 0)
        rc = -EIO;
    free(fs->fat);
    fs->fat = NULL;
    fs->fp = NULL;
    return rc;
}

/* ------------------------------------------------------------------ */
/* Directory entries and blocks                                        */
/* ------------------------------------------------------------------ */

int qfst_read_entry(qfst *fs, int i, qfst_direntry *e)
{
    long off = QFST_DIR_OFFSET + (long)i * sizeof(*e);
    if (fseek(fs->fp, off, SEEK_SET) != 0 ||
        fread(e, sizeof(*e), 1, fs->fp) != 1)
        return -EIO;
    return 0;
}

int qfst_write_entry(qfst *fs, int i, const qfst_direntry *e)
{
    long off = QFST_DIR_OFFSET + (long)i * sizeof(*e);
    if (fseek(fs->fp, off, SEEK_SET) != 0 ||
        fwrite(e, sizeof(*e), 1, fs->fp) != 1)
        return -EIO;
    return 0;
}

int qfst_find(qfst *fs, const char *name, qfst_direntry *e)
{
    for (int i = 0; i < QFST_NUM_ENTRIES; i++) {
        int rc = qfst_read_entry(fs, i, e);
        if (rc < 0)
            return rc;
        /*
        ** Only in-use entries can match. strncmp with the field size
        ** can't run past the end of a damaged entry with no NUL.
        */
        if (qfst_entry_in_use(e) &&
            strncmp(e->filename, name, sizeof(e->filename)) == 0)
            return i;
    }
    return -ENOENT;
}

int qfst_read_block(qfst *fs, uint16_t b, uint8_t *buf, uint32_t len)
{
    if (b >= fs->sb.total_blocks || len > fs->sb.bytes_per_block)
        return -EUCLEAN;
    if (fseek(fs->fp, qfst_block_offset(fs, b), SEEK_SET) != 0 ||
        fread(buf, 1, len, fs->fp) != len)
        return -EIO;
    return 0;
}

int qfst_write_block(qfst *fs, uint16_t b, const uint8_t *buf, uint32_t len)
{
    if (b == 0 || b >= fs->sb.total_blocks ||
        len > fs->sb.bytes_per_block)
        return -EUCLEAN;
    if (fseek(fs->fp, qfst_block_offset(fs, b), SEEK_SET) != 0 ||
        fwrite(buf, 1, len, fs->fp) != len)
        return -EIO;
    return 0;
}

/* ================================================================== */
/* PART 2: CHAIN, READ, ADD, DELETE, UNDELETE                                                   */
/* ================================================================== */
/*
** These five functions are what read_file, write_file, delete_file, and
** undelete_file call; the programs are only argument handling. Pieces
** of Part 1 they use:
**   fs->fat[b]                 the FAT entry of block b (in memory)
**   fs->sb                     the superblock (in memory)
**   fs->dirty = 1              "the FAT or superblock changed": qfst_sync
**                              and qfst_close write them back only if set
**   qfst_sync(fs)              write the FAT and superblock now
**   qfst_blocks_needed(fs, s)  ceil(s / B)
**   qfst_read_block / qfst_write_block / qfst_read_entry /
**   qfst_write_entry / qfst_find / qfst_name_valid / qfst_entry_in_use
** Return negative errno values exactly as qfst.h describes.
*/

/*
** qfst_chain (spec "Storing a File"; used by read_file and
** delete_file, and the model for check_qfs).
** Starting at e->starting_block, follow the FAT for exactly
** n = ceil(file_size / B) blocks and store their numbers in a malloc'd
** array. Check every step and return -EUCLEAN if:
**   - a block number is 0 (reserved) or >= total_blocks,
**   - a block's FAT entry is 0x0000 (free),
**   - a block is visited twice (a loop), or
**   - 0xFFFF appears before the last block, or the last block's entry
**     isn't 0xFFFF.
** An empty file has n = 0: still malloc at least 1 entry so the caller
** can always free() it.
*/
int qfst_chain(qfst *fs, const qfst_direntry *e, uint16_t **blocks,
               uint32_t *n)
{
    uint32_t N = fs -> sb.total_blocks;
    uint32_t count = qfst_blocks_needed(fs, e->file_size);

    *blocks = NULL;
    *n = 0;

    if (count == 0 && e -> starting_block != QFST_NO_BLOCK) {
        return -EUCLEAN;
    }
    if (count > N - 1) {
        return -EUCLEAN;
    }

    uint16_t *list = malloc((count > 0 ? count : 1) * sizeof(uint16_t));
    uint8_t *seen = calloc(N, 1);
    if (list == NULL || seen == NULL) {
        free(list);
        free(seen);
        return -ENOMEM;
    }

    uint32_t b = e -> starting_block;
    for (uint32_t i = 0; i < count; i++) {
        if (b == 0 || b >= N || seen[b]) {
            goto damaged;
        }
        seen[b] = 1;
        list[i] = (uint16_t)b;

        uint16_t next = fs -> fat[b];
        if (next == QFST_FAT_FREE) {
            goto damaged;
        }

        int last = (i == count - 1);
        if (last && next != QFST_FAT_END) {
            goto damaged;
        }
        if (!last && next == QFST_FAT_END) {
            goto damaged;
        }
        b = next;
    }

    free(seen);
    *blocks = list;
    *n = count;
    return 0;

damaged:
    free(seen);
    free(list);
    return -EUCLEAN;
}

/*
** qfst_read_data (used by read_file, and by a FUSE read).
** Copy up to `size` bytes of the file, starting `offset` bytes in, into
** buf; return how many were copied (0 at or past the end of the file).
** Byte pos of the file is byte pos % B of block chain[pos / B]. Never
** copy past file_size.
*/
long qfst_read_data(qfst *fs, const qfst_direntry *e, uint32_t offset,
                    uint32_t size, uint8_t *buf)
{
    uint32_t B = fs -> sb.bytes_per_block;

    if (offset >= e->file_size) {
        return 0;
    }
    if (size > e->file_size - offset) {
        size = e->file_size - offset;
    }

    uint16_t * chain;
    uint32_t n;
    int rc = qfst_chain(fs, e, &chain, &n);
    if (rc < 0) {
        return rc;
    } 

    uint8_t *block = malloc(B);
    if (block == NULL) {
        free(chain);
        return -ENOMEM;
    }

    uint32_t done = 0;
    while (done < size) {
        uint32_t pos = offset + done;
        uint32_t index = pos / B;
        uint32_t within = pos % B;
        uint32_t take = B - within;
        if (take > size - done) {
            take = size - done;
        }

        rc = qfst_read_block(fs, chain[index], block, B);
        if (rc < 0) {
            break;
        }
        memcpy(buf + done, block + within, take);
        done += take;
    }

    free(block);
    free(chain);
    return (rc < 0) ? rc : (long)done;
}

/*
** qfst_add (spec "Operations: Add a file"; used by write_file).
**
** Phase 1 checks everything and changes nothing: a valid, unused name; a
** free directory entry (never-used preferred over deleted); and n free
** blocks, lowest-numbered first. Phase 2 writes in a crash-safe order:
**   data blocks -> FAT + available_blocks (qfst_sync) -> directory entry
**   -> available_direntries.
** If the program dies part-way, the worst outcome is "lost" blocks (in
** use, in no file); a directory entry never points at free blocks.
*/
int qfst_add(qfst *fs, const char *name, const uint8_t *data,
             uint32_t size, uint8_t permissions)
{
    uint32_t B = fs->sb.bytes_per_block;
    uint32_t N = fs->sb.total_blocks;

    if (!qfst_name_valid(name))
        return -EINVAL;

    /* Scan all 255 entries: reject a duplicate, remember the two slots. */
    int unused = -1, deleted = -1;
    for (int i = 0; i < QFST_NUM_ENTRIES; i++) {
        qfst_direntry e;
        int rc = qfst_read_entry(fs, i, &e);
        if (rc < 0)
            return rc;
        unsigned char first = (unsigned char)e.filename[0];
        if (first == QFST_ENTRY_UNUSED) {
            if (unused < 0)
                unused = i;
        } else if (first == QFST_ENTRY_DELETED) {
            if (deleted < 0)
                deleted = i;
        } else if (strncmp(e.filename, name, sizeof(e.filename)) == 0) {
            return -EEXIST;
        }
    }
    int slot = (unused >= 0) ? unused : deleted;
    if (slot < 0)
        return -ENOSPC;                 /* directory is full */

    /* Find the n lowest-numbered free blocks (block 0 is never free). */
    uint32_t n = qfst_blocks_needed(fs, size);
    if (n > fs->sb.available_blocks)
        return -ENOSPC;
    uint16_t *blocks = malloc((n > 0 ? n : 1) * sizeof(uint16_t));
    if (blocks == NULL)
        return -ENOMEM;
    uint32_t found = 0;
    for (uint32_t b = 1; b < N && found < n; b++)
        if (fs->fat[b] == QFST_FAT_FREE)
            blocks[found++] = (uint16_t)b;
    if (found < n) {
        free(blocks);
        return -ENOSPC;
    }

    /* Step 1: the data. Only the file's own bytes go in the last block. */
    for (uint32_t i = 0; i < n; i++) {
        uint32_t len = (i < n - 1) ? B : size - i * B;
        int rc = qfst_write_block(fs, blocks[i], data + (size_t)i * B, len);
        if (rc < 0) {
            free(blocks);
            return rc;
        }
    }

    /* Step 2: link the chain in the FAT, then write FAT + superblock. */
    for (uint32_t i = 0; i < n; i++)
        fs->fat[blocks[i]] = (i < n - 1) ? blocks[i + 1] : QFST_FAT_END;
    fs->sb.available_blocks -= (uint16_t)n;
    fs->dirty = 1;
    int rc = qfst_sync(fs);
    if (rc < 0) {
        free(blocks);
        return rc;
    }

    /* Step 3: the directory entry (zeroed first, so unused bytes are 0). */
    qfst_direntry e;
    memset(&e, 0, sizeof(e));
    memcpy(e.filename, name, strlen(name));
    e.permissions = permissions;
    e.owner_id = 0;
    e.group_id = 0;
    e.starting_block = (n > 0) ? blocks[0] : QFST_NO_BLOCK;
    e.file_size = size;
    free(blocks);
    rc = qfst_write_entry(fs, slot, &e);
    if (rc < 0)
        return rc;

    /* Step 4: the directory count (written by the next sync or close). */
    fs->sb.available_direntries--;
    fs->dirty = 1;
    return slot;
}

/*
** qfst_delete (spec "Operations: Delete a file"; used by delete_file).
** The chain is fetched first: if it is damaged we return -EUCLEAN having
** changed nothing. The directory entry is written first (only its first
** byte changes, to 0xE5) and the FAT second, so a crash in between leaves
** lost blocks rather than a live file whose blocks are free.
*/
int qfst_delete(qfst *fs, const char *name)
{
    qfst_direntry e;
    int idx = qfst_find(fs, name, &e);
    if (idx < 0)
        return idx;                     /* -ENOENT or a read error */

    uint16_t *chain;
    uint32_t n;
    int rc = qfst_chain(fs, &e, &chain, &n);
    if (rc < 0)
        return rc;                      /* damaged: delete nothing */

    e.filename[0] = (char)QFST_ENTRY_DELETED;   /* rest of entry is kept */
    rc = qfst_write_entry(fs, idx, &e);
    if (rc < 0) {
        free(chain);
        return rc;
    }

    for (uint32_t i = 0; i < n; i++)
        fs->fat[chain[i]] = QFST_FAT_FREE;
    free(chain);
    fs->sb.available_blocks += (uint16_t)n;
    fs->sb.available_direntries++;
    fs->dirty = 1;                      /* qfst_close writes FAT + counts */
    return 0;
}

/*
** qfst_undelete (spec "Undelete"; used by undelete_file).
** Deleting wiped the file's FAT entries, so undelete ASSUMES the blocks
** were contiguous: s, s+1, ..., s+n-1. It cannot verify that, so for a
** file that was fragmented it can succeed and return the wrong data.
*/
int qfst_undelete(qfst *fs, const char *name)
{
    if (!qfst_name_valid(name))
        return -EINVAL;

    qfst_direntry e;
    if (qfst_find(fs, name, &e) >= 0)
        return -EEXIST;                 /* an in-use file has this name */

    size_t len = strlen(name);
    uint32_t N = fs->sb.total_blocks;
    int matched = 0;

    for (int i = 0; i < QFST_NUM_ENTRIES; i++) {
        int rc = qfst_read_entry(fs, i, &e);
        if (rc < 0)
            return rc;
        if ((unsigned char)e.filename[0] != QFST_ENTRY_DELETED)
            continue;
        /* Same length, and equal after the (overwritten) first char. */
        if (strnlen(e.filename, sizeof(e.filename)) != len ||
            strncmp(e.filename + 1, name + 1, sizeof(e.filename) - 1) != 0)
            continue;
        matched = 1;

        /* Can its n blocks, s .. s+n-1, be reclaimed? */
        uint32_t s = e.starting_block;
        uint32_t n = qfst_blocks_needed(fs, e.file_size);
        int ok = 1;
        if (n > 0) {
            if (s < 1 || s + n > N)
                ok = 0;
            for (uint32_t b = s; ok && b < s + n; b++)
                if (fs->fat[b] != QFST_FAT_FREE)
                    ok = 0;
        }
        if (!ok)
            continue;                   /* try the next matching entry */

        /* FAT first (qfst_sync), then the entry, then the count. */
        for (uint32_t k = 0; k < n; k++)
            fs->fat[s + k] = (k < n - 1) ? (uint16_t)(s + k + 1)
                                         : QFST_FAT_END;
        fs->sb.available_blocks -= (uint16_t)n;
        fs->dirty = 1;
        rc = qfst_sync(fs);
        if (rc < 0)
            return rc;

        e.filename[0] = name[0];
        rc = qfst_write_entry(fs, i, &e);
        if (rc < 0)
            return rc;
        fs->sb.available_direntries--;
        fs->dirty = 1;
        return i;
    }
    return matched ? -EBUSY : -ENOENT;
}
