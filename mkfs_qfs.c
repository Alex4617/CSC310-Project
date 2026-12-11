/*
** mkfs_qfs.c -- Format a disk image as a QFS-T (version 2) file system
**
** CSC310 Operating Systems -- Final Project: QFS-T, Fall 2026
**
** Team:    Tyler Smalley (tfsmalley)
**          Alex Pina
**
** Date:    December 11, 2026
**
** Description: Formats an existing image file as QFS-T: superblock, zeroed
**              directory, and a FAT with only entry 0 set. Data blocks are
**              never touched.
**
** Usage:   ./mkfs_qfs <image> [<label>]
**
** The image file must already exist; it is never created, truncated, or
** resized. For example:
**
**     dd if=/dev/zero of=test.img bs=1M count=1
**     ./mkfs_qfs test.img SAMPLE
**
** Formatting (spec, "Operations") writes exactly three things:
**   1. the superblock,
**   2. 8,160 zero bytes over the directory, and
**   3. the FAT: all zeros (every block free), except entry 0, which is
**      0xFFFE because block 0 is reserved.
** Data blocks aren't touched at all -- unlike version 1, a QFS-T data
** block has no flag byte to reset.
**
** Changes from the version 1 mkfs_qfs: the FAT size and block count come
** from qfst_geometry() (provided), the superblock has version 2 and
** fat_blocks, and step 3 writes the FAT instead of a flag byte in every
** block. Steps 1-3 are done below.
*/

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "qfst.h"

/* A label is at most 14 characters and contains no spaces. */
static int label_is_valid(const char *label)
{
    return strlen(label) <= QFST_MAX_LABEL && strchr(label, ' ') == NULL;
}

int main(int argc, char *argv[])
{
    if (argc < 2 || argc > 3) {
        fprintf(stderr, "Usage: %s <image> [<label>]\n", argv[0]);
        return 1;
    }
    const char *label = (argc == 3) ? argv[2] : "";
    if (!label_is_valid(label)) {
        fprintf(stderr, "Error: a label is at most %d characters and has "
                "no spaces\n", QFST_MAX_LABEL);
        return 1;
    }

    /* "rb+": read and write an existing file without truncating it. */
    FILE *fp = fopen(argv[1], "rb+");
    if (fp == NULL) {
        perror(argv[1]);
        return 1;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        perror(argv[1]);
        fclose(fp);
        return 1;
    }
    long size = ftell(fp);

    uint16_t B, F, N;
    int rc = qfst_geometry(size, &B, &F, &N);
    if (rc == -EFBIG) {
        fprintf(stderr, "Error: %s is %ld bytes; a QFS-T image is at most "
                "%ld bytes (120 MiB)\n", argv[1], size, QFST_MAX_IMAGE);
        fclose(fp);
        return 1;
    }
    if (rc < 0) {
        fprintf(stderr, "Error: %s is %ld bytes, too small for a QFS-T "
                "image\n", argv[1], size);
        fclose(fp);
        return 1;
    }

    /*
    ** format the image (spec, "Operations: Format").
    **   1. Build the superblock: fs_type, total_blocks = N,
    **      available_blocks = N - 1 (block 0 is reserved),
    **      bytes_per_block = B, 255 and 255 directory entries,
    **      version = QFST_VERSION, fat_blocks = F, reserved bytes 0, and
    **      the label (memset the struct to 0 first).
    **   2. Write it at offset 0, then 8,160 zero bytes for the directory.
    **   3. Write the FAT at offset 8192: F * B zero bytes, except that
    **      entry 0 is QFST_FAT_RESERVED (0xFFFE, bytes fe ff).
    **   Don't touch any data block. Close the file and check for errors.
    */

    /*
    ** Everything is built in memory first, then written in one pass:
    ** superblock (offset 0), directory (offset 32), FAT (offset 8192).
    ** calloc gives zeroed buffers, so "all zeros" costs nothing.
    */
    size_t dir_bytes = (size_t)QFST_FAT_OFFSET - QFST_DIR_OFFSET;
    size_t fat_bytes = (size_t)F * B;
    uint8_t *dir = calloc(dir_bytes, 1);
    uint8_t *fat = calloc(fat_bytes, 1);
    if (dir == NULL || fat == NULL) {
        fprintf(stderr, "Error: out of memory\n");
        free(dir);
        free(fat);
        fclose(fp);
        return 1;
    }

    qfst_superblock sb;
    memset(&sb, 0, sizeof(sb));             /* reserved bytes and label pad */
    sb.fs_type = QFST_MAGIC;
    sb.total_blocks = N;
    sb.available_blocks = N - 1;            /* block 0 is reserved */
    sb.bytes_per_block = B;
    sb.total_direntries = QFST_NUM_ENTRIES;
    sb.available_direntries = QFST_NUM_ENTRIES;
    sb.version = QFST_VERSION;
    sb.fat_blocks = F;
    strncpy(sb.label, label, QFST_MAX_LABEL);   /* label is <= 14 chars */

    /* FAT entry 0 = 0xFFFE, stored little-endian: bytes fe ff. */
    fat[0] = QFST_FAT_RESERVED & 0xFF;
    fat[1] = (QFST_FAT_RESERVED >> 8) & 0xFF;

    int ok = fseek(fp, 0, SEEK_SET) == 0 &&
             fwrite(&sb, sizeof(sb), 1, fp) == 1 &&
             fwrite(dir, 1, dir_bytes, fp) == dir_bytes &&
             fseek(fp, QFST_FAT_OFFSET, SEEK_SET) == 0 &&
             fwrite(fat, 1, fat_bytes, fp) == fat_bytes;
    if (!ok)
        perror(argv[1]);

    free(dir);
    free(fat);
    /* fclose can fail too (buffered data is flushed here). */
    if (fclose(fp) != 0) {
        if (ok)
            perror(argv[1]);
        return 1;
    }
    return ok ? 0 : 1;
}
