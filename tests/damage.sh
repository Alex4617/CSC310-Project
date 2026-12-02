#!/bin/bash
# damage.sh -- Make damaged copies of an image to test check_qfs
# Week 14, slide "Testing check_qfs: Break It on Purpose"
#
# Usage:  ./damage.sh sample.img [<dir with check_qfs>]
#
# Each recipe copies the image and overwrites a few bytes with printf and
# dd (conv=notrunc keeps the rest of the file). The offsets are for
# sample.img from Week 13: B = 512, F = 8, FAT entry b at 8192 + 2b.
# The expected tags are what a correct check_qfs reports.

IMG=$1
P=${2:-.}
poke() {   # poke <file> <offset> <bytes as \x escapes>
    printf "$3" | dd of="$1" bs=1 seek="$2" conv=notrunc status=none
}
try() {    # try <name> <expected tags> -- then the damage commands
    local name=$1 want=$2
    echo "== $name   (expect: $want)"
    "$P/check_qfs" "d_$name.img"
    echo
}

cp "$IMG" d_fat0.img;   poke d_fat0.img $((8192 + 0)) '\x00\x00'
try fat0 "FAT"
cp "$IMG" d_cross.img;  poke d_cross.img $((8192 + 2*2)) '\x05\x00'
try cross "CROSSLINK CHAIN LOST"
cp "$IMG" d_free.img;   poke d_free.img $((8192 + 2*3)) '\x00\x00'
try free "CHAIN COUNT"
cp "$IMG" d_lost.img;   poke d_lost.img $((8192 + 2*50)) '\xff\xff'
try lost "LOST COUNT"
cp "$IMG" d_count.img;  poke d_count.img 3 '\x63\x00'
try count "COUNT"
cp "$IMG" d_size.img;   poke d_size.img $((32 + 32*3 + 28)) '\xd0\x07'
try size "CHAIN"
