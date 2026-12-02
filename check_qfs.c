/*
** check_qfs.c -- Check a QFS-T image for consistency (like fsck)
**
** CSC310 Operating Systems -- QFS-T starter code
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
** status. YOURS: the five TODO sections, one per group of checks.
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
    ** TODO (SUPERBLOCK): if !geom_ok, report that the size isn't a legal
    ** QFS-T size; otherwise compare bytes_per_block, fat_blocks, and
    ** total_blocks with eB, eF, and eN. Also check total_direntries.
    */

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
        printf("(checking the rest using the geometry computed from the "
               "image size)\n");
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
    ** TODO (FAT): entry 0 must be QFST_FAT_RESERVED; entries 1 .. N-1
    ** must be 0x0000, 0xFFFF, or a valid block (valid_block); entries
    ** N .. fat_entries-1 must all be 0.
    */
    (void)fat_entries;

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
            /* TODO (DIRECTORY): is the whole entry 0? */
            continue;
        }
        if (first == QFST_ENTRY_DELETED) {
            free_entries++;
            continue;
        }
        in_use[i] = 1;

        /*
        ** TODO (DIRECTORY): report an invalid name (no NUL in the 23
        ** bytes, or !qfst_name_valid) and a name equal to an earlier
        ** in-use entry's. (Above, also report a never-used entry that
        ** isn't all zeros.)
        */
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
    ** TODO (CHAIN, CROSSLINK): for each in-use entry i, with
    ** n = ceil(file_size / B):
    **   - n == 0: its starting block must be 0xFFFF.
    **   - otherwise walk exactly n steps from starting_block, stopping at
    **     the first problem: a block that isn't valid, a free block, or
    **     one already owned by i (a loop) -> CHAIN; a block owned by
    **     another entry -> CROSSLINK (keep walking); 0xFFFF before step n,
    **     or no 0xFFFF at step n -> CHAIN. Set owner[b] = i as you go.
    */

    /*
    ** TODO (LOST, COUNT): count the free blocks (FAT entry 0) among 1 ..
    ** N-1, and the in-use blocks whose owner is still -1 (LOST: report
    ** once, with the count). Then compare available_blocks with the free
    ** blocks and available_direntries with free_entries (COUNT).
    */
    (void)in_use;            /* remove these (void) lines once you use them */
    (void)free_entries;
    (void)valid_block;
    (void)report;
    fprintf(stderr, "check_qfs: some checks are still TODOs\n");

    if (problems == 0)
        printf("No problems found\n");
    else
        printf("%d problem(s) found\n", problems);

    free(owner);
    free(fat);
    fclose(fp);
    return problems ? 1 : 0;
}
