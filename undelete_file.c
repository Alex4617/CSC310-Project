/*
** undelete_file.c -- Bring back a deleted file in a QFS-T image
**
** CSC310 Operating Systems -- Final Project: QFS-T, Fall 2026
**
** Team:    Tyler Smalley (tfsmalley)
**          Alex Pina
**
** Date:    December 11, 2026
**
** Description: Restores a deleted file by name (command-line wrapper
**              around qfst_undelete).
**
** This program only handles the command line;
** the work is in qfst.c (see the function it calls).
**
** Usage:   ./undelete_file <image> <name>
**
** <name> is the file's full name, including the first character that
** deleting overwrote with 0xE5 (list_information shows it as '?'). The
** procedure (spec, "Undelete") is in qfst_undelete():
**   1. fail if a file called <name> is in use;
**   2. look, in table order, at deleted entries whose name has the same
**      length as <name> and matches it after the first character;
**   3. assume the file was contiguous: blocks s .. s+n-1, where s is its
**      starting block and n = ceil(size / B), must all be free;
**   4. undelete the first entry that passes: restore the first character
**      and rebuild the chain s -> s+1 -> ... -> 0xFFFF in the FAT;
**   5. otherwise fail, changing nothing.
**
** Undelete can't always tell whether it got the right data: if the file
** was NOT contiguous and the run of blocks happens to be free, the
** "recovered" file contains other data after its first block. That is a
** real limitation of FAT-style undelete, not a bug in this program.
*/

#include <errno.h>
#include <stdio.h>
#include "qfst.h"

int main(int argc, char *argv[])
{
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <image> <name>\n", argv[0]);
        return 1;
    }

    qfst fs;
    int rc = qfst_open(&fs, argv[1], 1);
    if (rc < 0) {
        fprintf(stderr, "Error: %s: %s\n", argv[1], qfst_strerror(rc));
        return 1;
    }

    rc = qfst_undelete(&fs, argv[2]);
    if (rc == -EEXIST)
        fprintf(stderr, "Error: a file called %s is already in use\n",
                argv[2]);
    else if (rc == -ENOENT)
        fprintf(stderr, "Error: no deleted file matches %s\n", argv[2]);
    else if (rc == -EBUSY)
        fprintf(stderr, "Error: %s can't be undeleted: some of its blocks "
                "have been reused\n", argv[2]);
    else if (rc < 0)
        fprintf(stderr, "Error: %s: %s\n", argv[2], qfst_strerror(rc));

    int crc = qfst_close(&fs);
    if (crc < 0 && rc >= 0) {
        fprintf(stderr, "Error: %s: %s\n", argv[1], qfst_strerror(crc));
        rc = crc;
    }
    return (rc < 0) ? 1 : 0;
}
