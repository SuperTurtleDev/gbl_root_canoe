#!/usr/bin/env bash
set -euo pipefail
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
kernel=${1:?Usage: bash tests/qemu.sh /path/to/arm64-Image [pass|remount|sparse|wrong-size|missing|collision|rollback|direct-io|fallback|no-mount]}
scenario=${2:-pass}
case "$scenario" in
    pass|remount|sparse|wrong-size|missing|collision|rollback|direct-io|fallback|no-mount|unload-idle) ;;
    *) echo "Unknown scenario: $scenario" >&2; exit 1 ;;
esac
blocksize=${BLOCK_SIZE:-4096}
direct_io=${DIRECT_IO:-1}
if [[ $scenario == direct-io ]]; then
    blocksize=512
    direct_io=1
fi
case "$direct_io" in 0|1) ;; *) exit 1 ;; esac
case "$blocksize" in 512|4096) ;; *) exit 1 ;; esac
filesystem=${QMCS_FS:-ext4}
loop_max_part=${LOOP_MAX_PART:-0}
case "$loop_max_part" in 0|7) ;; *) exit 1 ;; esac
case "$filesystem" in ext4|vfat) ;; *) exit 1 ;; esac
if [[ $filesystem == vfat && $scenario == sparse ]]; then
    echo 'vfat cannot represent the sparse-file rejection fixture' >&2
    exit 1
fi
work=$(mktemp -d "${TMPDIR:-/tmp}/ksuota2-qemu.XXXXXXXX")
echo "QEMU artifacts: $work"
mkdir -p "$work/ram/"{proc,sys,kmod,mnt/vendor/qmcs} "$work/images"
printf '%s' "$scenario" > "$work/ram/scenario"
printf '%s\n' "$blocksize" > "$work/ram/blocksize"
printf '%s\n' "$direct_io" > "$work/ram/direct_io"
printf '%s' "$filesystem" > "$work/ram/filesystem"
${CROSS_COMPILE:-aarch64-linux-gnu-}gcc -static -O2 -Wall -Wextra -Werror \
    "$root/tests/early-init.c" -o "$work/ram/init"
cp "${MODULE_FILE:-$root/ksuota2.ko}" "$work/ram/ksuota2.ko"
cp "${MODULE_FILE:-$root/ksuota2.ko}" "$work/ram/kmod/ksuota2.ko"
printf '%s\n' 'protect=init_boot_a,init_boot_b' > "$work/ram/ksuota_config"
if [[ -n ${DIRECT_IO:-} || $scenario == direct-io ]]; then
    printf 'direct_io=%s\n' "$direct_io" >> "$work/ram/ksuota_config"
fi
${CROSS_COMPILE:-aarch64-linux-gnu-}gcc -DBH_TEST_LOAD_ONLY -std=gnu11 -nostdlib \
    -static -ffreestanding -fno-builtin -fno-stack-protector \
    -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident -fno-pie -no-pie \
    -mgeneral-regs-only -mstrict-align -ffunction-sections -fdata-sections \
    -Os -Wall -Wextra -Werror -Wl,--build-id=none -Wl,--gc-sections -s \
    "$root/../init/hookinit.c" -o "$work/ram/module-loader"
"${SECILC:-secilc}" -c 30 -o "$work/ram/policy" -f /dev/null "$root/tests/selinux.cil"
dd if=/dev/zero of="$work/ram/disk.img" bs=1M count=12 status=none
printf 'label: gpt\nstart=%s, size=%s, name="init_boot_a"\nstart=%s, size=%s, name="init_boot_b"\n' \
    "$((1048576 / blocksize))" "$((4194304 / blocksize))" \
    "$((5242880 / blocksize))" "$((4194304 / blocksize))" |
    sfdisk --quiet --sector-size "$blocksize" "$work/ram/disk.img"
dd if=/dev/zero bs=1M count=4 status=none | tr '\000' '\132' > "$work/images/init_boot_a.img"
cp --sparse=never "$work/images/init_boot_a.img" "$work/images/init_boot_b.img"
case "$scenario" in
    sparse) truncate -s 0 "$work/images/init_boot_b.img"; truncate -s 4M "$work/images/init_boot_b.img" ;;
    wrong-size) truncate -s 17 "$work/images/init_boot_b.img" ;;
    missing) rm "$work/images/init_boot_b.img" ;;
esac
dd if=/dev/zero of="$work/ram/qmcs.img" bs=1M count=32 status=none
if [[ $filesystem == vfat ]]; then
    mkfs.vfat -S 4096 "$work/ram/qmcs.img"
    mcopy -i "$work/ram/qmcs.img" "$work/images/"*.img ::/
else
    mkfs.ext4 -q -F -b 4096 -d "$work/images" "$work/ram/qmcs.img"
fi
(cd "$work/ram" && find . -print0 | cpio --null --quiet -o -H newc) | gzip -1 > "$work/ram.gz"
if [[ ${PREPARE_ONLY:-0} == 1 ]]; then
    exit 0
fi
result=0
timeout "${QEMU_TIMEOUT:-90}" qemu-system-aarch64 \
    -M virt,gic-version=3 -cpu max -m 1536 -smp 2 -nographic -no-reboot \
    -kernel "$kernel" -initrd "$work/ram.gz" \
    -append "console=ttyAMA0 earlycon=pl011,0x9000000 rdinit=/init panic=1 loglevel=7 loop.max_part=$loop_max_part selinux=1 enforcing=1" \
    > "$work/qemu.log" 2>&1 || result=$?
grep -E 'Linux version|TEST |ksuota2|Unknown symbol|module_layout|BUG:|WARNING:|panic|Oops:' "$work/qemu.log" || true
if [[ $result != 0 ]] || ! grep -q '^TEST PASS' "$work/qemu.log" || \
    grep -Eq 'TEST FAILED|BUG:|WARNING:|Kernel panic|Oops:' "$work/qemu.log"; then
    tail -60 "$work/qemu.log"
    exit 1
fi
if [[ $scenario == direct-io ]] && \
    ! grep -q 'activation failed=-22 stage=loop-direct-io' "$work/qemu.log"; then
    echo 'Expected direct-I/O alignment rejection was not observed' >&2
    exit 1
fi
stage1_count=$(grep -c 'ksuota2: stage1 begin;' "$work/qemu.log" || true)
stage2_count=$(grep -c 'ksuota2: stage2 begin;' "$work/qemu.log" || true)
expected_stage1=1
expected_stage2=1
case "$scenario" in
    no-mount) expected_stage2=0 ;;
    unload-idle) expected_stage1=0; expected_stage2=0 ;;
esac
if [[ $stage1_count != "$expected_stage1" || $stage2_count != "$expected_stage2" ]]; then
    echo "Unexpected stage execution count: stage1=$stage1_count stage2=$stage2_count" >&2
    exit 1
fi
if [[ $scenario == fallback ]] && ! grep -q 'stage2 completing missed stage1' "$work/qemu.log"; then
    echo 'Expected VH fallback was not exercised' >&2
    exit 1
fi
