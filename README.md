# QFS-T Starter Code

CSC310 Operating Systems — Final Project, Fall 2026

This starter gives you the C plumbing for QFS-T: the updated header,
opening an image, loading and writing back the FAT, reading and writing
directory entries and blocks, and the command-line wrappers. You write the
parts the project is about: following chains, allocating blocks, adding,
deleting, and undeleting files, and checking an image for consistency.

**This README adds to the project handout.** Everything in the handout and
the QFS-T specification still applies. The handout's due date (Wednesday
12/9, 5:00 PM), point values, and output formats are unchanged. Where this
README says something the handout doesn't, this README is correct.

## Contents

| File | Status | What it is |
|---|---|---|
| `qfst.h` | **Provided** | The QFS-T version of last year's `qfs.h`: constants, the packed superblock and directory entry, the `qfst` struct for an open image, and every library function's declaration |
| `qfst.c` | **Part 1 provided, Part 2 yours** | Part 1: geometry, names, `qfst_open`/`qfst_sync`/`qfst_close`, entries, blocks, `qfst_find`. Part 2: five functions marked TODO |
| `mkfs_qfs.c` | **TODO** | Arguments, label, image size, and geometry are done; you write the formatting |
| `list_information.c` | **TODO** | Opening and `print_row()` are done; you print the listing |
| `read_file.c` | Provided | Calls `qfst_find` and `qfst_read_data` |
| `write_file.c` | Provided | Calls `qfst_add` |
| `delete_file.c` | Provided | Calls `qfst_delete` |
| `undelete_file.c` | Provided | Calls `qfst_undelete` |
| `check_qfs.c` | **TODO** | Reading the image, choosing a geometry, `report()`, the summary, and exit codes are done; you write the five groups of checks |
| `Makefile` | Provided | `make` builds the seven programs; `make qfst_fuse` builds the extra credit |
| `images/sample.img` | Provided | The Week 13 sample image |
| `images/sample-listing.txt` | Provided | Exactly what `list_information images/sample.img` must print |
| `tests/` | Provided | `roundtrip.sh`, `damage.sh`, `boundaries.sh` from Week 14 |

Everything compiles as handed out. Until you finish a TODO, the program that
needs it prints a "not implemented yet" message and exits with status 1,
without changing the image.

## What you write

| TODO | Where | Spec section | Makes this program work | Handout points |
|---|---|---|---|---|
| Formatting | `mkfs_qfs.c` | Operations: Format | `mkfs_qfs` | 10 |
| The listing | `list_information.c` | (handout format) | `list_information` | 10 |
| `qfst_chain`, `qfst_read_data` | `qfst.c` | Storing a File | `read_file` | 10 |
| `qfst_add` | `qfst.c` | Operations: Add a file | `write_file` | 20 |
| `qfst_delete` | `qfst.c` | Operations: Delete a file | `delete_file` | 15 |
| `qfst_undelete` | `qfst.c` | Undelete | `undelete_file` | 15 |
| SUPERBLOCK, FAT, DIRECTORY, CHAIN/CROSSLINK, LOST/COUNT | `check_qfs.c` | Consistency | `check_qfs` | 20 |

Each TODO's comment lists the steps and the error values to return.

### Grading with the starter

- Correctness is tested exactly as the handout says: images byte for byte,
  files by SHA-256, `list_information` line by line, and `check_qfs` by its
  set of tags.
- Code quality is graded on **your** code: the TODOs and anything you add
  or change. The provided code isn't graded for style.
- You may change provided code, but keep every function in `qfst.h` with
  the same name, arguments, and meaning, and keep the error conventions.
- **You don't have to use the starter.** If your group already wrote its
  own header and library, you can keep them or mix the two. The handout's
  requirements are the same either way.

## Using the library

`qfst_open()` reads the superblock and **the whole FAT** into memory.
Everything after that works on the copy in memory:

```c
qfst fs;
int rc = qfst_open(&fs, "test.img", 1);    /* 1 = read and write */
/* fs.sb         the superblock                                      */
/* fs.fat[b]     FAT entry of block b                                */
/* fs.data_offset  D = 8192 + F * B, where block 0 starts            */
...
fs.fat[b] = QFST_FAT_END;                  /* change the FAT in memory */
fs.sb.available_blocks -= 1;
fs.dirty = 1;                              /* REQUIRED: see below      */
rc = qfst_close(&fs);                      /* writes FAT + superblock  */
```

- **Set `fs->dirty = 1` whenever you change `fs->fat` or `fs->sb`.**
  `qfst_sync()` and `qfst_close()` write them back only when it's set.
  Forgetting it is the most likely bug in Part 2: your program "works",
  but the change never reaches the image, and `check_qfs` finds an entry
  pointing at free blocks.
- `qfst_sync(fs)` writes the FAT and superblock *now*. `qfst_add` and
  `qfst_undelete` need it to put their writes in a safe order (below).
- Library functions return `0` (or an index or a count) on success and a
  **negative `errno`** on failure: `-ENOENT`, `-EEXIST`, `-ENOSPC`,
  `-EINVAL`, `-EBUSY` (undelete: blocks reused), `-EUCLEAN` (damaged
  chain), `-EIO`, and `-ENOSYS` (not written yet). The provided programs
  print the matching message with `qfst_strerror()`. This is also the
  convention FUSE uses, so the extra credit can return these values
  directly.
- `qfst_find()` already skips never-used **and deleted** entries, so a
  deleted file's leftover name can't be found by mistake.

## Write order

The spec says what each operation changes; the starter also fixes the
*order* of the writes, so that a crash part-way through can only leave
*lost blocks* (in use, but in no file — wasted space that `check_qfs`
reports), never a file pointing at blocks the FAT calls free:

| Operation | Order |
|---|---|
| Add a file (`qfst_add`) | data blocks → FAT and `available_blocks` (`qfst_sync`) → directory entry → `available_direntries` |
| Delete a file (`qfst_delete`) | directory entry (`0xE5`) → FAT and both counts (written at close) |
| Undelete (`qfst_undelete`) | FAT and `available_blocks` (`qfst_sync`) → directory entry → `available_direntries` |

The final image is the same in any order, so this doesn't change what the
tests compare. It is what the Week 14 lecture covers, and it's fair game
for the checkpoint and the demo questions.

## Suggested order of work

1. `make`, then read `qfst.h` and Part 1 of `qfst.c`. Compare `qfst.h` with
   last year's `qfs.h` (the Week 14 slides walk through every change).
2. `list_information`, until
   `./list_information images/sample.img | diff - images/sample-listing.txt`
   prints nothing.
3. `mkfs_qfs`; check a new image with `list_information` and `xxd`.
4. `qfst_chain` and `qfst_read_data`: `read_file` on `sample.img`'s files.
5. `qfst_add`, then `qfst_delete`, then `qfst_undelete`.
6. `check_qfs`, one group of checks at a time, testing each with
   `tests/damage.sh`.

## Testing

Run these from this folder after `make`:

```
./list_information images/sample.img | diff - images/sample-listing.txt
tests/roundtrip.sh .                 # write/read/delete/undelete, check_qfs every step
tests/damage.sh images/sample.img .  # six damaged images and the tags to expect
tests/boundaries.sh .                # mkfs_qfs at every block-size boundary
make clean                           # also removes damage.sh's d_*.img files
```

`roundtrip.sh` needs every program working; it stops at the first failure
and says which step failed. Until `check_qfs` is finished, it prints
"check_qfs: some checks are still TODOs" and reports no problems, so don't
trust a clean check until you've finished it.

## Submission

As in the handout, one zip per group. With the starter it contains:
`Makefile`, `qfst.h`, `qfst.c`, the seven program `.c` files,
`qfst_fuse.c` (only if you attempted the extra credit), and your group's
`README.md`. **Replace this README** with your own: every member and their
contributions, when undelete can be trusted, the extra-credit tier
attempted, anything that doesn't work, and your AI Usage Statement. Leave
out `images/`, `tests/`, executables, and disk images.

## Extra credit (FUSE)

The starter has no FUSE code; follow the FUSE setup guide on Canvas. Put
your driver in `qfst_fuse.c` and build it with `make qfst_fuse`. The
library does the real work:

- **Tier 1 (read-only):** `qfst_open(&fs, image, 0)`; `getattr` and `open`
  use `qfst_find`; `readdir` loops over `qfst_read_entry` and
  `qfst_entry_in_use`; `read` is `qfst_read_data` at the offset FUSE gives
  you.
- **Tier 2 (whole-file writes):** `create` is `qfst_add` with no data;
  `unlink` is `qfst_delete`; for `write`, collect the bytes in memory and,
  when the file is closed, replace the file with `qfst_delete` then
  `qfst_add`. Call `qfst_sync` after each change, since FUSE keeps the
  image open until you unmount.
