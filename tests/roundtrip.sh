#!/bin/bash
# roundtrip.sh -- Round-trip tests for your QFS-T programs
# Week 14, slide "Round-Trip Testing"
#
# Usage:  ./roundtrip.sh [<dir with your programs>]     (default: .)
#
# Makes a fresh 1 MiB image and test files at the sizes that catch
# off-by-one errors for 512-byte blocks, then checks that:
#   write -> read gives back the same bytes        (cmp)
#   delete -> undelete -> read gives them back     (cmp)
#   check_qfs is clean after every step
# It stops at the first failure and says which step failed.

P=${1:-.}
set -u
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
cd "$WORK" || exit 1
fail() { echo "FAIL: $*"; exit 1; }
check() { "$P/check_qfs" t.img > check.out ||
          { cat check.out; fail "check_qfs after: $1"; }; }
case "$P" in /*) ;; *) P="$OLDPWD/$P" ;; esac

dd if=/dev/zero of=t.img bs=1M count=1 status=none
"$P/mkfs_qfs" t.img TEST || fail "mkfs_qfs"
check "mkfs_qfs"

# 0 bytes, 1, B-1, B, B+1, 3 whole blocks, and a larger file
SIZES="0 1 511 512 513 1536 20000"
for s in $SIZES; do
    head -c "$s" /dev/urandom > "f$s.bin"
    "$P/write_file" t.img "f$s.bin" || fail "write_file f$s.bin"
    check "write_file f$s.bin"
done
for s in $SIZES; do
    "$P/read_file" t.img "f$s.bin" out.bin || fail "read_file f$s.bin"
    cmp -s "f$s.bin" out.bin || fail "f$s.bin read back differently"
done
echo "write -> read: ok"

for s in $SIZES; do
    "$P/delete_file" t.img "f$s.bin" || fail "delete_file f$s.bin"
    check "delete_file f$s.bin"
done
for s in $SIZES; do
    "$P/undelete_file" t.img "f$s.bin" || fail "undelete_file f$s.bin"
    check "undelete_file f$s.bin"
    "$P/read_file" t.img "f$s.bin" out.bin || fail "read after undelete"
    cmp -s "f$s.bin" out.bin || fail "f$s.bin differs after undelete"
done
echo "delete -> undelete -> read: ok"

# Errors must leave the image unchanged.
before=$(sha256sum < t.img)
"$P/write_file" t.img f1.bin 2>/dev/null && fail "duplicate name accepted"
"$P/delete_file" t.img nope 2>/dev/null && fail "deleted a missing file"
"$P/undelete_file" t.img f1.bin 2>/dev/null && fail "undeleted a file in use"
[ "$(sha256sum < t.img)" = "$before" ] || fail "an error changed the image"
echo "error cases: ok"
echo "All round-trip tests passed."
