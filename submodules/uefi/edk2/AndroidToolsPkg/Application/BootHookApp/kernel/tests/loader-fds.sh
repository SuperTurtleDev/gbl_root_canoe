#!/usr/bin/env bash
set -euo pipefail
directory=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
kernel=${1:?Usage: bash loader-fds.sh /path/to/arm64-Image /path/to/loader-init}
loader=${2:?Provide the loader ELF to test}
work=$(mktemp -d "${TMPDIR:-/tmp}/loader-fds.XXXXXXXX")
echo "Loader FD test artifacts: $work"
mkdir -p "$work/ram/dev" "$work/ram/proc"
cp "$loader" "$work/ram/init"
chmod 0755 "$work/ram/init"
${CROSS_COMPILE:-aarch64-linux-gnu-}gcc -static -O2 -Wall -Wextra -Werror \
    "$directory/loader-fds.c" -o "$work/ram/init.real"
(cd "$work/ram" && find . -print0 | cpio --null --quiet -o -H newc) | gzip -1 > "$work/ram.gz"
result=0
timeout 45 qemu-system-aarch64 -M virt,gic-version=3 -cpu max -m 1024 -smp 2 \
    -nographic -no-reboot -kernel "$kernel" -initrd "$work/ram.gz" \
    -append 'console=ttyAMA0 rdinit=/init panic=1 loglevel=7' > "$work/qemu.log" 2>&1 || result=$?
grep -E 'Linux version|boothook:|LOADER FD|TEST |BUG:|WARNING:|Kernel panic|Oops:' "$work/qemu.log" || true
if [[ $result != 0 ]] || ! grep -q '^TEST PASS loader FD inheritance' "$work/qemu.log" || \
    grep -Eq 'TEST FAILED|BUG:|WARNING:|Kernel panic|Oops:' "$work/qemu.log"; then
    exit 1
fi
