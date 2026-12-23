#!/bin/sh
# End-to-end test of BootHookApp under qemu-system-aarch64, with the real GKI
# kernel and the real init_boot and vendor_boot ramdisks of a device.
#
#   firmware   AAVMF, the distribution's EDK2 for the qemu virt machine
#   BOOTAA64   BootHookApp with its payload next to it: init and kmod/*.ko
#   abl_a.img  FakeAbl (FakeAbl.c), packaged like a stock ABL image, behind
#              the ELF wrapper and volume header of the firmware's own abl.img
#   inputs     kernel and ramdisks, unpacked from the firmware with magiskboot
#              and put back the way the ABL loads them
#
# FakeAbl lays the kernel, the ramdisks, the bootconfig and the device tree
# out the way the ABL does and jumps to the kernel. The serial console then
# carries the kernel's log with everything the payload's init and the modules
# write to /dev/kmsg. The full log is kept in $WORK/serial.log.
#
# Usage: run.sh [--control]     without BootHookApp, to tell the two apart
#        env: FW (firmware directory)      MAGISKBOOT
#             KMODS (directory with *.ko)  TIMEOUT (seconds, default 300)
#             WORK  CODE (AAVMF_CODE.fd)   VARS (AAVMF_VARS.fd)

set -eu

cd "$(dirname "$0")"
WORK=${WORK:-/tmp/boothook_qemu}
FW=${FW:-/home/wyb/Documents/mainline/repos/iceland-fw}
MAGISKBOOT=${MAGISKBOOT:-/home/wyb/Documents/hmbird/work/tools/magiskboot}
KMODS=${KMODS:-/home/wyb/ksuota}
UEFI=${UEFI:-$(cd ../../../../../.. && pwd)}
TOOLS=$UEFI/edk2/Build/AndroidToolsPkg/RELEASE_CLANG35/AARCH64
CODE=${CODE:-/usr/share/AAVMF/AAVMF_CODE.no-secboot.fd}
VARS=${VARS:-/usr/share/AAVMF/AAVMF_VARS.fd}
CONTROL=
if [ "${1:-}" = "--control" ]; then
  CONTROL=--control
fi

for Needed in "$TOOLS/BootHookApp.efi" "$TOOLS/FakeAbl.efi" "$UEFI/build/boothook-init" \
              "$CODE" "$VARS" "$MAGISKBOOT" "$FW/abl.img" "$FW/boot.img" \
              "$FW/init_boot.img" "$FW/vendor_boot.img"; do
  if [ ! -f "$Needed" ]; then
    echo "missing: $Needed"
    exit 2
  fi
done

# ---- what the ABL loads, out of the firmware images
INPUTS=$WORK/inputs
UNPACK=$WORK/unpack
rm -rf "$INPUTS" "$UNPACK"
mkdir -p "$INPUTS" "$UNPACK"
for Image in boot init_boot vendor_boot; do
  mkdir -p "$UNPACK/$Image"
  # magiskboot exits non-zero for images it considers unusual; judge it by its files
  (cd "$UNPACK/$Image" && "$MAGISKBOOT" unpack -h "$FW/$Image.img" > unpack.log 2>&1) || true
done
for Wanted in "$UNPACK/boot/kernel" "$UNPACK/init_boot/ramdisk.cpio" \
              "$UNPACK/vendor_boot/bootconfig" "$UNPACK/vendor_boot/unpack.log"; do
  if [ ! -f "$Wanted" ]; then
    echo "magiskboot did not produce $Wanted"
    exit 2
  fi
done
if ! ls "$UNPACK"/vendor_boot/vendor_ramdisk/*.cpio > /dev/null 2>&1; then
  echo "magiskboot found no vendor ramdisk in $FW/vendor_boot.img"
  exit 2
fi
cp "$UNPACK/boot/kernel" "$INPUTS/Image"
(cd "$UNPACK/init_boot" && "$MAGISKBOOT" compress=lz4_legacy ramdisk.cpio "$INPUTS/boot_ramdisk.bin")
# the vendor ramdisk area is its fragments back to back
for Fragment in "$UNPACK"/vendor_boot/vendor_ramdisk/*.cpio; do
  (cd "$(dirname "$Fragment")" && "$MAGISKBOOT" compress=lz4_legacy \
      "$(basename "$Fragment")" "$(basename "$Fragment").lz4")
done
cat "$UNPACK"/vendor_boot/vendor_ramdisk/*.cpio.lz4 > "$INPUTS/vendor_ramdisk.bin"
cp "$UNPACK/vendor_boot/bootconfig" "$INPUTS/bootconfig.txt"
# the cmdline the ABL passes on: the one in vendor_boot, and a console for QEMU
sed -n 's/^CMDLINE *\[\(.*\)\]$/\1/p' "$UNPACK/vendor_boot/unpack.log" > "$INPUTS/cmdline.txt"
printf ' console=ttyAMA0 earlycon loglevel=7' >> "$INPUTS/cmdline.txt"
ls -la "$INPUTS"

# QEMU's device tree for the virt machine, where the real ABL has the one from
# vendor_boot. Its GPIO is a pl061, whose peripheral id registers the kernel's
# amba_read_periphid() may only reach through an external abort under TCG; the
# boot does not need it.
qemu-system-aarch64 -machine virt,dumpdtb="$INPUTS/dtb" -cpu cortex-a57 -smp 4 -m 2G > /dev/null 2>&1 || true
fdtput -t s "$INPUTS/dtb" /pl061@9030000 status disabled

# ---- the disk
python3 mkimages.py "$WORK" --tools "$TOOLS" --init "$UEFI/build/boothook-init" \
    --inputs "$INPUTS" --kmod "$KMODS" --template "$FW/abl.img" $CONTROL

# ---- the machine
cp "$VARS" "$WORK/vars.fd"
timeout "${TIMEOUT:-300}" qemu-system-aarch64 -machine virt -cpu cortex-a57 -smp 4 -m 2G \
    -nographic -no-reboot \
    -drive if=pflash,format=raw,file="$CODE",readonly=on \
    -drive if=pflash,format=raw,file="$WORK/vars.fd" \
    -drive if=none,file="$WORK/disk.img",format=raw,id=hd0,cache=unsafe \
    -device virtio-blk-device,drive=hd0 \
    > "$WORK/serial.log" 2>&1 < /dev/null || true

# ---- what came out of the serial console
echo "---- $WORK/serial.log ($(wc -l < "$WORK/serial.log") lines) ----"
sed 's/\x1b\[[0-9;=]*[A-Za-z]//g' "$WORK/serial.log" | tr -d '\r' > "$WORK/serial.txt"
grep -a -n -E 'BootHook|FakeAbl|boothook|Linux version|initramfs|[Bb]ootconfig|ksuota|KSU|Kernel panic|reboot|Initramfs' \
    "$WORK/serial.txt" | cut -c1-200 | head -80
