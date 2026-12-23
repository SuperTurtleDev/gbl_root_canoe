# BootHookApp

[中文](README_zh.md)

> A Bootkit but used to install KSU.

BootHookApp is a UEFI bootkit that runs under the superfastboot BDS. It does
not patch the ABL image. When the stock ABL is about to leave the firmware via
`ExitBootServices`, it inserts a payload `/init` and `/kmod/*.ko` archive in
front of the bootconfig in the initrd, so the kernel first loads `kernelsu.ko`
and `ksuota.ko` and then hands over to the original `/init`. `ksuota.ko`
redirects block-device I/O for `abl_a` / `abl_b` to the shadow images
`abl_a.img` / `abl_b.img` on the qmcs partition.

It is built to survive OTA updates, factory resets and bootloader re-locks, and
its **only purpose is to make loading KernelSU convenient on devices you own**.

## Legal Notice

- This project and BootHookApp are for study, research and personal use only on
  devices **you own or are explicitly authorized to use**. Do not use them on
  devices without authorization, to bypass another device's security controls,
  to intrude, to cause damage, to distribute malware, or for any other illegal
  purpose.
- This tool hooks the boot chain and changes how the kernel loads its init, and
  relies on an unlocked bootloader or a vulnerable boot environment. Using,
  flashing or deploying it can cause **bricking, data loss, voided warranty,
  failed OTA/system updates, and failures of security features such as AVB,
  SELinux, SafetyNet, banking or DRM apps**. Back up first and proceed entirely
  at your own risk.
- The code is provided "AS IS", without warranty of any kind, express or
  implied. The authors and contributors are not liable for any direct or
  indirect loss, legal responsibility or device damage.
- Check the laws, warranty terms and service agreements in your jurisdiction
  before using it. If you are unsure whether it is allowed, do not use it.
  Continuing to use it means you understand and accept the above notice.

## Purpose

- Technically, BootHookApp is a UEFI bootkit: it takes over the stock ABL boot
  flow and rewrites the initrd, but does not modify the ABL partition or the
  ABL image contents.
- Its **sole purpose** is to let users load KernelSU on their own devices. It
  contains no other payload, backdoor, data exfiltration or remote control.
- Surviving OTA, factory reset and BL re-lock only serves to keep this loading
  method available after system updates, resets or re-locks. It is not intended
  to evade security controls on devices you do not own.
- This tool does not guarantee hiding root or bypassing any detection. To hide
  root/unlocked-state checks you need to lock the bootloader according to this
  project's re-lock flow (which may wipe data, see below), and you must judge
  the risk yourself.

## How It Works

1. BDS reads `ENTRIES.CFG` from the root of the qmcs partition and runs
   `BootHookApp.efi`.
2. `BootHookApp.efi` reads `abl_a.img` / `abl_b.img` from its own directory
   (picking the active slot from the GPT attributes or `ActiveSlot`), extracts
   the stock `LinuxLoader.efi`, and loads it without modifying the ABL image.
3. Before `ExitBootServices`, it builds a cpio archive containing the payload
   `init`, `kmod/*.ko` and an optional `ksu_config` next to the application,
   inserts it ahead of the bootconfig in the initrd, and updates the initrd
   range in the device tree.
4. The kernel runs the payload `init` first. It resolves module symbols via
   `/proc/kallsyms`, replaces the vermagic, loads every `.ko` in `/kmod` in
   sorted filename order via `init_module`, then links `/init` back to
   `/init.real` (a copy of the original init) and executes it, returning to the
   normal boot flow.
5. During early mounts, `ksuota.ko` hides the real `abl_a` / `abl_b` device
   nodes and exposes virtual block devices backed by the `abl_a.img` /
   `abl_b.img` loop files on qmcs. OTA writes to the abl partitions therefore
   land in the shadow images, while the real `abl_a` / `abl_b` partitions keep
   the old `ablrepo` ABL.

See [`kernel/README.md`](kernel/README.md) for the module's detailed behavior,
parameters and limitations.

## Prerequisites

1. **superfastboot BDS installed**: install it as described in the repository's
   top-level README / Wiki, with `BDS.efi` written raw to the `efisp` partition
   and BDS booting normally.
2. **Downgrade the real ABL partitions**: flash the real `abl_a` and `abl_b`
   slots with `ablrepo/<product>/abl.img` from this repository (`<product>` is
   `getprop ro.product.name`), after verifying it against `abl.sha256` in the
   same directory. Both slots must be downgraded; only downgrading the current
   slot will lose the GBL vulnerability after a slot switch or OTA and BDS will
   no longer boot.
   - Watch the ABL anti-rollback risk and confirm it is safe for your device.
   - `abl_a.img` / `abl_b.img` on qmcs are **stock images from the official OTA
     package**, used by BootHookApp and as `ksuota` shadow backing files; they
     are **not** the `ablrepo` images to flash into the real partitions.
3. **qmcs partition available**: the device's `qmcs` partition (vfat, mount
   point `/mnt/vendor/qmcs/`) is mountable and writable from Android. The
   partition is named `qmcs`, not `qcms`.
4. **KernelSU module**: prepare a `kernelsu.ko` compatible with the target
   kernel (built or obtained from KernelSU by the user; it is not bundled
   here).

## Deployment Layout

The following directory tree must be deployed at the root of the qmcs mount
point `/mnt/vendor/qmcs/`:

```text
/mnt/vendor/qmcs/
├── abl_a.img          # image from the official OTA package, aligned to the real abl_a partition size
├── abl_b.img          # image from the official OTA package, aligned to the real abl_b partition size
├── BootHookApp.efi    # prepends the KSU loader to the INITRD
├── init               # init of the initrd payload
├── ENTRIES.CFG        # defines boot entries
└── kmod
    ├── kernelsu.ko    # KSU
    └── ksuota.ko      # OTA hook; redirects the abl partitions to the shadow images
```

| File | Description |
| --- | --- |
| `abl_a.img` / `abl_b.img` | `abl.img` from the official OTA package. The file size must exactly equal the real `abl_a` / `abl_b` partition capacity and it must be a fully allocated raw image (not sparse and without holes). BootHookApp reads the active slot's image; `ksuota.ko` uses it as that partition's shadow backend. |
| `BootHookApp.efi` | UEFI application that loads the stock ABL and prepends the KSU loader to the initrd. |
| `init` | Payload `/init`: loads `/kmod/*.ko` and then hands over to the original init. |
| `ENTRIES.CFG` | BDS boot entry definitions at the volume root; BDS scans it and adds the entries. |
| `kmod/kernelsu.ko` | KernelSU LKM, provided by the user. |
| `kmod/ksuota.ko` | OTA hook kernel module that redirects `abl_a` / `abl_b` to `abl_a.img` / `abl_b.img`. Built from `kernel/` in this directory (the build output is named `ksuota2.ko`; copy/rename it to `ksuota.ko` for deployment; the payload init recognizes both names). |

### Preparing `abl_a.img` / `abl_b.img`

`abl_a.img` and `abl_b.img` must be full raw images the size of the real
partitions. The official OTA `abl.img` may be smaller than the partition, so
pad it to the partition size. Do not extend it sparsely without writing zeros:
`ksuota.ko` checks capacity, `st_blocks` and `SEEK_HOLE` and rejects unsuitable
images. On the device as root, for example:

```sh
for slot in a b; do
  size=$(blockdev --getsize64 /dev/block/by-name/abl_$slot)
  dd if=/dev/zero of=abl_$slot.img bs=4096 count=$((size / 4096)) status=none
  dd if=/path/to/official/abl.img of=abl_$slot.img bs=4096 conv=notrunc,fsync status=none
done
```

(If the partition size is not a multiple of 4096, adjust the block size or
length accordingly; the final size must equal `blockdev --getsize64`.)

### `ENTRIES.CFG`

Each line of a volume-root `ENTRIES.CFG` is one boot entry; line order is the
boot attempt order. When the file is at the qmcs root, a path without `(d,p)`
lives on the qmcs volume. Minimal example:

```text
# Start BootHookApp on qmcs from BDS
KSU:\BootHookApp.efi
```

Arguments after the path are passed to BootHookApp as its LoadOptions; for
example `KSU:\BootHookApp.efi --noroot` skips the initrd injection, and
`--slot=a` / `--slot=b` forces the slot. If BDS already has other entries (for
example an entry that boots Android directly), move this entry to the front in
BDS's **Boot Entries Priority** menu, or remove/move the old entry that would
bypass BootHookApp; otherwise BDS tries the old entry first and never reaches
BootHookApp.

## Build

From the repository root:

```sh
# Build BootHookApp.efi and the payload init (separate target, not part of CI's tools build)
make -C submodules/uefi boothook
# Outputs:
#   submodules/uefi/build/BootHookApp.efi
#   submodules/uefi/build/boothook-init
# Clean: make -C submodules/uefi boothook-clean

# Rebuild only the payload init (output: init/init)
make -C submodules/uefi/edk2/AndroidToolsPkg/Application/BootHookApp/init

# Build the ksuota kernel module (needs Podman and the DDK image)
cd submodules/uefi/edk2/AndroidToolsPkg/Application/BootHookApp
./kernel/build.sh W=1
# Output: kernel/ksuota2.ko; copy/rename it to kmod/ksuota.ko for deployment
```

`kernelsu.ko` must be prepared separately and placed in `kmod/`. See
[`kernel/README.md`](kernel/README.md) for the DDK image, KMI checks,
`direct_io` and other parameters, and the module's limitations.

## Usage

1. Complete the prerequisites: install `BDS.efi` and downgrade the real
   `abl_a` / `abl_b` partitions to the `ablrepo` version.
2. Mount the qmcs partition at `/mnt/vendor/qmcs/` from Android, copy all files
   according to the tree above, and `sync`.
3. Configure `/mnt/vendor/qmcs/ENTRIES.CFG` and make sure BDS's boot order runs
   `BootHookApp.efi` first.
4. Reboot the device and enter BDS (superfastboot) as usual when the unlock
   warning appears. BDS runs `BootHookApp.efi`, which loads the stock ABL image
   and boots Android.
5. After Android boots, verify:

   ```sh
   cat /sys/module/ksuota2/parameters/state   # 2 means redirection active; negative means failure
   cat /sys/module/ksuota2/parameters/stage1_state
   cat /sys/module/ksuota2/parameters/stage2_state
   dmesg | grep ksuota2
   ```

   KernelSU's manager should show it working. `/dev/block/by-name/abl_a` and
   `abl_b` point at virtual block devices and the original nodes are backed up
   as `.<node>.bak` in the same directory (see `kernel/README.md`).

## OTA, Factory Reset and BL Re-lock

- Once the module is active, OTA or other processes reading/writing `abl_a` /
  `abl_b` are redirected by `ksuota.ko` to `abl_a.img` / `abl_b.img` on qmcs,
  while the real partitions keep the old `ablrepo` ABL. The deployment files on
  qmcs are not wiped by OTA or factory reset, so after a reboot BDS can still
  start BootHookApp.
- While the module is active, do not truncate, punch holes in, or replace
  `abl_a.img` / `abl_b.img`, and do not force-unload the module. To modify or
  unload it, follow `kernel/README.md` to stop users and confirm restoration
  first.
- **Hiding root**: if you need to hide root/unlocked state from detection, lock
  the bootloader (using this project's re-lock flow). Be aware that locking may
  wipe data, or make data inaccessible if the TEE state is inconsistent. Back
  up first and accept the risk.

## Tests

- `test/run.sh`: host unit tests (needs gcc/clang, python3, liblz4, optional
  GNU cpio).
- `test/qemu/run.sh`: end-to-end QEMU test for BootHookApp (needs AAVMF,
  magiskboot, test firmware and kernel/ramdisks; paths are passed via
  environment variables).
- `kernel/tests/qemu.sh`, `kernel/tests/matrix.py`: QEMU tests for
  `ksuota.ko`'s two-stage protection/redirection. See
  [`kernel/README.md`](kernel/README.md).

## References

- Top-level [`README.md`](../../../../../../README.md) and the Wiki: BDS
  installation, `ablrepo` downgrade and re-lock instructions.
- [`kernel/README.md`](kernel/README.md): `ksuota.ko` parameters, two-stage
  flow, limitations and test records.
