# Makefile -- build the QFS-T programs
#
#   make             build the seven required programs
#   make qfst_fuse   build the FUSE driver (extra credit; needs libfuse3-dev)
#   make clean       remove everything that was built
#
# Every program is built from its own .c file plus the shared library
# qfst.c, and is rebuilt whenever qfst.c or qfst.h changes.

CC     := gcc
CFLAGS ?= -Wall -Wextra -std=gnu11 -g

PROGS := mkfs_qfs list_information read_file write_file delete_file \
         undelete_file check_qfs

.PHONY: all clean

all: $(PROGS)

%: %.c qfst.c qfst.h
	$(CC) $(CFLAGS) $< qfst.c -o $@

# pkg-config supplies the compiler and linker flags for libfuse 3,
# including -D_FILE_OFFSET_BITS=64, which FUSE requires.
qfst_fuse: qfst_fuse.c qfst.c qfst.h
	$(CC) $(CFLAGS) $$(pkg-config --cflags fuse3) qfst_fuse.c qfst.c \
	    -o $@ $$(pkg-config --libs fuse3)

clean:
	rm -f $(PROGS) qfst_fuse d_*.img
