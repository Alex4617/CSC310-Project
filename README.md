# CSC310 Final Project: QFS-T

Fall 2026

# Group members and contributions

- **Tyler Smalley** (tfsmalley): first versions of `mkfs_qfs.c`, `list_information.c`, `qfst_chain`, `qfst_read_data`, and a first draft of `qfst_add`.
- **Alex Pina**: fixed the bugs in code; wrote `qfst_delete`, `qfst_undelete`, a rewritten `qfst_add`, and all of `check_qfs.c`; testing; this README.

# Status

All seven required programs are complete and build with no warnings (`make`). We did not attempt the FUSE extra credit.

# When can undelete be trusted?

Deleting a file clears its FAT entries, so undelete can only assume the files blocks were contiguous. It is reliable for a file whose blocks were consecutive and not yet reused but a fragmented file can be recovered successfully with the wrong data after its first block with nothing in the image can tell.

# AI Usage Statement

AI involvement: Medium - 

Verified: Built with `make` (no warnings). Ran the course test scripts (`roundtrip.sh`, `damage.sh`, `boundaries.sh`) and compared `list_information` to the sample listing. Ran the programs under Valgrind with no errors.

Least confident about: N/A
