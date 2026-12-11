/*
** write_file.c -- Add a file to a QFS-T image
**
** CSC310 Operating Systems -- Final Project: QFS-T, Fall 2026
**
** Team:    Tyler Smalley (tfsmalley)
**          Alex Pina
**
** Date:    December 11, 2026
**
** Description: Copies a local file into an image (command-line wrapper
**              around qfst_add).
**
** This program only handles the command line;
** the work is in qfst.c (see the function it calls).
**
** Usage:   ./write_file <image> <local_name>
**
** Copies <local_name> from the current directory into the image under the
** same name, with permissions 0x17, owner 0, and group 0. All the rules
** (spec, "Operations") are in qfst_add(): the name must be valid and not
** in use; the entry is the first never-used one, or else the first
** deleted one; the blocks are the lowest-numbered free ones; and if
** anything is missing, nothing changes.
*/

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include "qfst.h"

/* Read a whole local file into a malloc'd buffer; NULL on error. */
static uint8_t *read_local_file(const char *name, uint32_t *size)
{
    FILE *in = fopen(name, "rb");
    if (in == NULL) {
        perror(name);
        return NULL;
    }
    long len = -1;
    if (fseek(in, 0, SEEK_END) == 0)
        len = ftell(in);
    rewind(in);
    if (len < 0 || len > QFST_MAX_IMAGE) {
        fprintf(stderr, "Error: %s: can't read it, or it's too large\n",
                name);
        fclose(in);
        return NULL;
    }
    uint8_t *data = malloc(len > 0 ? (size_t)len : 1);
    if (data == NULL || fread(data, 1, (size_t)len, in) != (size_t)len) {
        fprintf(stderr, "Error: can't read %s\n", name);
        free(data);
        fclose(in);
        return NULL;
    }
    fclose(in);
    *size = (uint32_t)len;
    return data;
}

int main(int argc, char *argv[])
{
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <image> <local_name>\n", argv[0]);
        return 1;
    }
    const char *name = argv[2];
    if (!qfst_name_valid(name)) {
        fprintf(stderr, "Error: %s: a QFS-T name is 1-%d printable "
                "characters, with no spaces or '/'\n", name, QFST_MAX_NAME);
        return 1;
    }

    uint32_t size;
    uint8_t *data = read_local_file(name, &size);
    if (data == NULL)
        return 1;

    qfst fs;
    int rc = qfst_open(&fs, argv[1], 1);       /* read and write */
    if (rc < 0) {
        fprintf(stderr, "Error: %s: %s\n", argv[1], qfst_strerror(rc));
        free(data);
        return 1;
    }

    rc = qfst_add(&fs, name, data, size, QFST_DEFAULT_PERMS);
    if (rc == -EEXIST)
        fprintf(stderr, "Error: %s already exists in %s\n", name, argv[1]);
    else if (rc == -ENOSPC)
        fprintf(stderr, "Error: not enough room in %s for %s\n", argv[1],
                name);
    else if (rc < 0)
        fprintf(stderr, "Error: %s: %s\n", name, qfst_strerror(rc));

    /* qfst_close writes the changed FAT and superblock. */
    int crc = qfst_close(&fs);
    if (crc < 0 && rc >= 0) {
        fprintf(stderr, "Error: %s: %s\n", argv[1], qfst_strerror(crc));
        rc = crc;
    }
    free(data);
    return (rc < 0) ? 1 : 0;
}
