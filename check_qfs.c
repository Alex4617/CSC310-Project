/*
** check_qfs.c -- Check a QFS-T image for consistency (like fsck)
**
** CSC310 Operating Systems -- Final Project: QFS-T, Fall 2026
**
** Team:    Tyler Smalley (tfsmalley)
**          Alex Pina
**
** Date:    December 11, 2026
**
** Description: Read-only consistency checker (like fsck). Reports every
**              rule violation in spec Section 12 under its tag, and works
**              on damaged images without trusting any field.
**
** Usage:   ./check_qfs <image>
**
** Tests every rule in the spec's "Consistency" section and prints one line
** per problem found, starting with a tag that says which kind it is:
**
**     SUPERBLOCK   a superblock field disagrees with the image size
**     FAT          a FAT entry holds a value it can't hold (bad pointer)
**     DIRECTORY    an invalid or duplicate name, or a damaged unused entry
**     CHAIN        a file's chain is wrong: bad block, free block, loop,
**                  or a length that doesn't match the file's size
**     CROSSLINK    two files' chains share a block
**     LOST         blocks in use that belong to no file ("lost clusters")
**     COUNT        available_blocks or available_direntries is wrong
**
** The last line is "No problems found" or "<n> problem(s) found".
** Exit status: 0 = consistent, 1 = problems found, 2 = couldn't check.
**
** PROVIDED: reading the superblock, FAT, and directory yourself (not
** through qfst_open, which refuses damaged images), choosing a usable
** geometry, report(), the owner[] array, the summary line, and the exit
** status. The checks themselves (SUPERBLOCK, FAT, DIRECTORY,
** CHAIN/CROSSLINK, LOST/COUNT) are our work.
**
** check_qfs never changes the image: it opens it read-only. It also can't
** use qfst_open() from the library, because qfst_open() refuses images
** whose superblock is damaged -- exactly the images check_qfs must
** examine. So it reads the superblock, FAT, and directory itself.
*/

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "qfst.h"

static int problems = 0;

/*
** Report one problem, printf-style, with the tag first. The format
** attribute lets gcc check the arguments as it does for printf.
*/
__attribute__((format(printf, 2, 3)))
static void report(const char *tag, const char *fmt, ...)
{
    va_list ap;
    printf("%s: ", tag);
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    problems++;
}

/* Is `b` a legal next-block value: a real block other than block 0? */
static int valid_block(uint32_t b, uint32_t N)
{
    return b >= 1 && b < N;
}

int main(int argc, char *argv[])
{
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <image>\n", argv[0]);
        return 2;
    }
    FILE *fp = fopen(argv[1], "rb");
    if (fp == NULL) {
        perror(argv[1]);
        return 2;
    }
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);

    /* ---------------- 1. Superblock ---------------- */
    qfst_superblock sb;
    if (fseek(fp, 0, SEEK_SET) != 0 || fread(&sb, sizeof(sb), 1, fp) != 1 ||
        sb.fs_type != QFST_MAGIC) {
        fprintf(stderr, "Error: %s is not a QFS image\n", argv[1]);
        fclose(fp);
        return 2;
    }
    if (sb.version != QFST_VERSION) {
        fprintf(stderr, "Error: %s is QFS version %u, not 2\n", argv[1],
                sb.version);
        fclose(fp);
        return 2;
    }

    uint16_t eB, eF, eN;                   /* expected from the size */
    int geom_ok = (qfst_geometry(size, &eB, &eF, &eN) == 0);
    /*
    ** SUPERBLOCK: the image size decides B, F, and N (spec, "Block Size,
    ** FAT Size, and Block Count"). Any superblock field that disagrees
    ** is reported; so is a total_direntries other than 255.
    */
    if (!geom_ok) {
        report("SUPERBLOCK", "image size %ld bytes is not a legal QFS-T "
               "size", size);
    } else {
        if (sb.bytes_per_block != eB)
            report("SUPERBLOCK", "bytes_per_block is %u, but the image "
                   "size requires %u", sb.bytes_per_block, eB);
        if (sb.fat_blocks != eF)
            report("SUPERBLOCK", "fat_blocks is %u, but the image size "
                   "requires %u", sb.fat_blocks, eF);
        if (sb.total_blocks != eN)
            report("SUPERBLOCK", "total_blocks is %u, but the image size "
                   "requires %u", sb.total_blocks, eN);
    }
    if (sb.total_direntries != QFST_NUM_ENTRIES)
        report("SUPERBLOCK", "total_direntries is %u, not %d",
               sb.total_direntries, QFST_NUM_ENTRIES);

    /*
    ** Decide which geometry to check the rest with. Use the superblock's
    ** if it is usable (legal block size, FAT and data fit in the file);
    ** otherwise fall back to the values computed from the image size.
    */
    uint32_t B = sb.bytes_per_block, F = sb.fat_blocks, N = sb.total_blocks;
    int usable = (B == 512 || B == 1024 || B == 2048) && F > 0 && N >= 2 &&
                 N <= F * B / 2 &&
                 QFST_FAT_OFFSET + (long)(F + N) * B <= size;
    if (!usable) {
        if (!geom_ok) {
            printf("%d problem(s) found\n", problems);
            fclose(fp);
            return 1;                       /* nothing more can be checked */
        }
        B = eB;
        F = eF;
        N = eN;
        fprintf(stderr, "(checking the rest using the geometry computed "
                "from the image size)\n");
    }

    /* ---------------- 2. FAT values ---------------- */
    uint32_t fat_entries = F * B / 2;
    uint16_t *fat = malloc((size_t)F * B);
    if (fat == NULL || fseek(fp, QFST_FAT_OFFSET, SEEK_SET) != 0 ||
        fread(fat, B, F, fp) != F) {
        fprintf(stderr, "Error: can't read the FAT\n");
        free(fat);
        fclose(fp);
        return 2;
    }

    /*
    ** FAT: entry 0 is the reserved marker; entries 1 .. N-1 are free,
    ** end-of-chain, or a real block number (otherwise: a bad pointer);
    ** entries past the last block don't describe anything and are 0.
    */
    if (fat[0] != QFST_FAT_RESERVED)
        report("FAT", "entry 0 is 0x%04X, not 0x%04X", fat[0],
               QFST_FAT_RESERVED);
    for (uint32_t b = 1; b < N; b++)
        if (fat[b] != QFST_FAT_FREE && fat[b] != QFST_FAT_END &&
            !valid_block(fat[b], N))
            report("FAT", "entry %u holds 0x%04X, which is not a valid "
                   "block number", b, fat[b]);
    uint32_t stray = 0, first_stray = 0;
    for (uint32_t b = N; b < fat_entries; b++)
        if (fat[b] != 0 && stray++ == 0)
            first_stray = b;
    if (stray > 0)
        report("FAT", "%u entr%s past the last block aren't 0 (first: "
               "entry %u)", stray, stray == 1 ? "y" : "ies", first_stray);

    /* ---------------- 6. Directory names ---------------- */
    qfst_direntry dir[QFST_NUM_ENTRIES];
    if (fseek(fp, QFST_DIR_OFFSET, SEEK_SET) != 0 ||
        fread(dir, sizeof(qfst_direntry), QFST_NUM_ENTRIES, fp) !=
            QFST_NUM_ENTRIES) {
        fprintf(stderr, "Error: can't read the directory\n");
        free(fat);
        fclose(fp);
        return 2;
    }

    int in_use[QFST_NUM_ENTRIES];
    uint32_t free_entries = 0;
    for (int i = 0; i < QFST_NUM_ENTRIES; i++) {
        const qfst_direntry *e = &dir[i];
        unsigned char first = (unsigned char)e->filename[0];
        in_use[i] = 0;
        if (first == QFST_ENTRY_UNUSED) {
            free_entries++;
            /* A never-used entry must be entirely zero. */
            const uint8_t *raw = (const uint8_t *)e;
            for (size_t k = 1; k < sizeof(*e); k++)
                if (raw[k] != 0) {
                    report("DIRECTORY", "entry %d is never used but "
                           "isn't all zeros", i);
                    break;
                }
            continue;
        }
        if (first == QFST_ENTRY_DELETED) {
            free_entries++;
            continue;
        }
        in_use[i] = 1;

        /*
        ** In-use entry: its name must have a NUL within the 23 bytes, be
        ** a valid name, and differ from every earlier in-use entry's.
        */
        char name[sizeof(e->filename) + 1];
        memcpy(name, e->filename, sizeof(e->filename));
        name[sizeof(e->filename)] = '\0';
        if (memchr(e->filename, '\0', sizeof(e->filename)) == NULL ||
            !qfst_name_valid(name))
            report("DIRECTORY", "entry %d has an invalid name", i);
        for (int j = 0; j < i; j++)
            if (in_use[j] &&
                strncmp(dir[j].filename, e->filename,
                        sizeof(e->filename)) == 0) {
                report("DIRECTORY", "entries %d and %d have the same "
                       "name \"%s\"", j, i, name);
                break;
            }
    }

    /* ---------------- 3 and 4. Chains and ownership ---------------- */
    /*
    ** owner[b] is the index of the entry whose chain includes block b,
    ** or -1. Walking each chain fills it in; a block that already has a
    ** different owner is cross-linked.
    */
    int *owner = malloc(N * sizeof(int));
    if (owner == NULL) {
        perror("malloc");
        free(fat);
        fclose(fp);
        return 2;
    }
    for (uint32_t b = 0; b < N; b++)
        owner[b] = -1;

    /*
    ** For each in-use file, walk exactly n = ceil(size / B) steps from
    ** its starting block, stopping at the first CHAIN problem. owner[b]
    ** records the first file to reach block b; reaching a block another
    ** file owns is a CROSSLINK (and the walk continues). walk[b] holds
    ** i + 1 while file i is walking, which detects a loop even through
    ** blocks owned by someone else.
    */
    int *walk = calloc(N, sizeof(int));
    if (walk == NULL) {
        perror("calloc");
        free(owner);
        free(fat);
        fclose(fp);
        return 2;
    }
    for (int i = 0; i < QFST_NUM_ENTRIES; i++) {
        if (!in_use[i])
            continue;
        const qfst_direntry *e = &dir[i];
        char name[sizeof(e->filename) + 1];
        memcpy(name, e->filename, sizeof(e->filename));
        name[sizeof(e->filename)] = '\0';

        uint32_t n = (e->file_size + B - 1) / B;
        if (n == 0) {
            if (e->starting_block != QFST_NO_BLOCK)
                report("CHAIN", "%s: it is empty but its starting block "
                       "is %u, not 0xFFFF", name, e->starting_block);
            continue;
        }
        uint32_t b = e->starting_block;
        for (uint32_t step = 0; step < n; step++) {
            if (!valid_block(b, N)) {
                report("CHAIN", "%s: block %u in its chain (step %u of "
                       "%u) is not a valid block number", name, b,
                       step + 1, n);
                break;
            }
            if (fat[b] == QFST_FAT_FREE) {
                report("CHAIN", "%s: block %u in its chain is marked "
                       "free", name, b);
                break;
            }
            if (walk[b] == i + 1) {
                report("CHAIN", "%s: its chain loops back to block %u",
                       name, b);
                break;
            }
            walk[b] = i + 1;
            if (owner[b] < 0) {
                owner[b] = i;
            } else if (owner[b] != i) {
                char other[sizeof(e->filename) + 1];
                memcpy(other, dir[owner[b]].filename,
                       sizeof(e->filename));
                other[sizeof(e->filename)] = '\0';
                report("CROSSLINK", "%s and %s both use block %u", other,
                       name, b);
            }

            uint16_t next = fat[b];
            if (step == n - 1) {
                if (next != QFST_FAT_END)
                    report("CHAIN", "%s: its chain continues past the "
                           "%u block(s) its size needs", name, n);
                break;
            }
            if (next == QFST_FAT_END) {
                report("CHAIN", "%s: its chain ends after %u block(s), "
                       "but its size needs %u", name, step + 1, n);
                break;
            }
            b = next;
        }
    }
    free(walk);

    /*
    ** LOST: blocks 1 .. N-1 that are in use (FAT entry nonzero) but that
    ** no file's chain reached. COUNT: the superblock's two free counts
    ** against what the FAT and directory actually show.
    */
    uint32_t free_blocks = 0, lost = 0, first_lost = 0;
    for (uint32_t b = 1; b < N; b++) {
        if (fat[b] == QFST_FAT_FREE) {
            free_blocks++;
        } else if (owner[b] < 0) {
            if (lost++ == 0)
                first_lost = b;
        }
    }
    if (lost > 0)
        report("LOST", "%u block(s) are in use but belong to no file "
               "(first: %u)", lost, first_lost);
    if (sb.available_blocks != free_blocks)
        report("COUNT", "available_blocks is %u, but %u blocks are free",
               sb.available_blocks, free_blocks);
    if (sb.available_direntries != free_entries)
        report("COUNT", "available_direntries is %u, but %u entries are "
               "free", sb.available_direntries, free_entries);

    if (problems == 0)
        printf("No problems found\n");
    else
        printf("%d problem(s) found\n", problems);

    free(owner);
    free(fat);
    fclose(fp);
    return problems ? 1 : 0;
}
