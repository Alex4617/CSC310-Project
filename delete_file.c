/*
** delete_file.c -- Delete a file from a QFS-T image
**
** CSC310 Operating Systems -- Final Project: QFS-T, Fall 2026
**
** Team:    Tyler Smalley (tfsmalley)
**          Alex Pina
**
** Date:    December 11, 2026
**
** Description: Deletes a file from an image (command-line wrapper around
**              qfst_delete): FAT entries freed, directory entry marked 0xE5.
**
** This program only handles the command line;
** the work is in qfst.c (see the function it calls).
**
** Usage:   ./delete_file <image> <stored_name>
**
** Deleting a file (spec, "Operations") frees its blocks by setting their
** FAT entries to 0, and marks its directory entry deleted by writing 0xE5
** over the first byte of the name. The rest of the entry -- the other
** characters of the name, the starting block, and the size -- is kept, so
** that undelete_file can bring the file back. No data block is touched.
**
** Compare version 1, where deleting wrote 0 to each block's flag byte
** and zeroed all 32 bytes of the entry, leaving nothing to undelete from.
*/

#include <errno.h>
#include <stdio.h>
#include "qfst.h"

int main(int argc, char *argv[])
{
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <image> <stored_name>\n", argv[0]);
        return 1;
    }

    qfst fs;
    int rc = qfst_open(&fs, argv[1], 1);
    if (rc < 0) {
        fprintf(stderr, "Error: %s: %s\n", argv[1], qfst_strerror(rc));
        return 1;
    }

    rc = qfst_delete(&fs, argv[2]);
    if (rc == -ENOENT)
        fprintf(stderr, "Error: %s: no such file in %s\n", argv[2],
                argv[1]);
    else if (rc < 0)
        fprintf(stderr, "Error: %s: %s; nothing was deleted\n", argv[2],
                qfst_strerror(rc));

    int crc = qfst_close(&fs);
    if (crc < 0 && rc >= 0) {
        fprintf(stderr, "Error: %s: %s\n", argv[1], qfst_strerror(crc));
        rc = crc;
    }
    return (rc < 0) ? 1 : 0;
}
