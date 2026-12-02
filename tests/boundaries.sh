#!/bin/bash
# boundaries.sh -- Images at the block-size boundaries
# Week 14, slide "Images at the Boundaries"
#
# Usage:  ./boundaries.sh [<dir with mkfs_qfs and list_information>]
#
# truncate -s makes a file of exactly the given size (full of zeros,
# without using disk space for them), so we can test mkfs_qfs at each
# point where the spec's rules change.

P=${1:-.}
for size in 9727 9728 1048576 31457280 31457281 62914560 62914561 \
            125829120 125829121; do
    rm -f b.img
    truncate -s "$size" b.img
    printf "%10s bytes: " "$size"
    if "$P/mkfs_qfs" b.img 2>/dev/null; then
        "$P/list_information" b.img |
            awk -F': *' '/Block size|Total blocks|FAT blocks/ {printf "%s=%s  ", $1, $2}'
        echo
    else
        echo "refused"
    fi
done
rm -f b.img
