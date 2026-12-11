/*
** read_file.c -- Copy a file out of a QFS-T image
**
** CSC310 Operating Systems -- Final Project: QFS-T, Fall 2026
**
** Team:    Tyler Smalley (tfsmalley)
**          Alex Pina
**
** Date:    December 11, 2026
**
** Description: Copies one file out of an image, following its chain
**              through the FAT via the shared library.
**
** This program only handles the command line;
** the work is in qfst.c (see the function it calls).
**
** Usage:   ./read_file <image> <stored_name> <local_name>
**
** The only change from version 1 is how the chain is followed: the next
** block comes from the FAT, not from the end of the block, and each block
** holds B bytes of data instead of B - 3. qfst_read_data() does both; the
** file is copied in pieces of 64 KiB so that a large file never has to
** fit in memory all at once.
*/

#include <stdio.h>
#include <stdlib.h>
#include "qfst.h"

#define CHUNK 65536

int main(int argc, char *argv[])
{
    if (argc != 4) {
        fprintf(stderr, "Usage: %s <image> <stored_name> <local_name>\n",
                argv[0]);
        return 1;
    }

    qfst fs;
    int rc = qfst_open(&fs, argv[1], 0);       /* read-only */
    if (rc < 0) {
        fprintf(stderr, "Error: %s: %s\n", argv[1], qfst_strerror(rc));
        return 1;
    }

    /* Look the file up before creating the local copy. */
    qfst_direntry e;
    rc = qfst_find(&fs, argv[2], &e);
    if (rc < 0) {
        fprintf(stderr, "Error: %s: %s\n", argv[2], qfst_strerror(rc));
        qfst_close(&fs);
        return 1;
    }

    FILE *out = fopen(argv[3], "wb");
    uint8_t *buf = malloc(CHUNK);
    if (out == NULL || buf == NULL) {
        perror(argv[3]);
        if (out)
            fclose(out);
        free(buf);
        qfst_close(&fs);
        return 1;
    }

    int status = 0;
    for (uint32_t off = 0; off < e.file_size; ) {
        long got = qfst_read_data(&fs, &e, off, CHUNK, buf);
        if (got <= 0) {
            fprintf(stderr, "Error: %s: %s\n", argv[2],
                    got < 0 ? qfst_strerror((int)got) : "short read");
            status = 1;
            break;
        }
        if (fwrite(buf, 1, (size_t)got, out) != (size_t)got) {
            perror(argv[3]);
            status = 1;
            break;
        }
        off += (uint32_t)got;
    }

    free(buf);
    if (fclose(out) != 0) {
        perror(argv[3]);
        status = 1;
    }
    if (status != 0)
        remove(argv[3]);            /* don't leave a partial copy behind */
    qfst_close(&fs);
    return status;
}
