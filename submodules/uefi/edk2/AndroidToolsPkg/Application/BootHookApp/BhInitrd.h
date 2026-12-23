/** @file
 *  initrd inspection for BootHookApp: locates the bootconfig, and finds the
 *  /init Linux would end up running in a ramdisk it never has to understand.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef __BH_INITRD_H__
#define __BH_INITRD_H__

#include "BhCpio.h"

#define BH_INITRD_BOOTCONFIG_MAGIC  "#BOOTCONFIG\n"

/* The effective /init of an initrd, as the last entry of that name in stream
 * order (later archives overwrite earlier ones). */
typedef struct {
  BOOLEAN  Found;
  UINT32   Mode;
  UINT32   Uid;
  UINT32   Gid;
  UINT8   *Body;      /* file content, or the link target including its NUL */
  UINTN    BodySize;
} BH_INITRD_INIT;

/* Finds the bootconfig the way get_boot_config_from_initrd() does: the
 * "#BOOTCONFIG\n" trailer at the end of the initrd, a u32 size and checksum in
 * front of it. *BootconfigOffset is where the bootconfig text starts, or Size
 * when there is none (boot image header versions 0 to 3). Returns FALSE when a
 * trailer is present but does not check out; Linux then leaves the text inside
 * the initramfs stream, where it stops the unpacking we depend on. */
BOOLEAN
BhInitrdFindBootconfig (
  IN CONST UINT8   *Initrd,
  IN UINTN         Size,
  OUT UINTN        *BootconfigOffset
  );

/* Walks [0, PrefixSize) exactly like unpack_to_rootfs(): LZ4 legacy blocks,
 * gzip members and raw cpio, in order, each one decompressed and scanned.
 * Succeeds only when every byte is accounted for and an /init was seen. */
BOOLEAN
BhInitrdScan (
  IN CONST UINT8       *Initrd,
  IN UINTN             PrefixSize,
  OUT BH_INITRD_INIT   *Init
  );

VOID
BhInitrdInitClear (
  IN OUT BH_INITRD_INIT  *Init
  );

/* Builds the archive holding init.real, a standalone copy of the original
 * /init with the same type, permission bits and owner. */
BOOLEAN
BhInitrdBuildInitReal (
  IN CONST BH_INITRD_INIT  *Init,
  OUT BH_CPIO_WRITER       *W
  );

/* Size of the initrd BhInitrdAssemble() builds, or 0 when its inputs are not
 * usable (A and B must be finished archives, which end 4-aligned). */
UINTN
BhInitrdNewSize (
  IN UINTN  OriginalSize,
  IN UINTN  BootconfigOffset,
  IN UINTN  SizeA,
  IN UINTN  SizeB
  );

/* Builds [original up to the bootconfig][NUL bytes][A][B][bootconfig]. The
 * bootconfig stays the last thing in the initrd so Linux still finds, checks
 * and cuts it off before unpacking; A then lands after every original archive
 * and before B, so /init becomes ours and /init.real the original.
 *
 * The NUL run is (4 - BootconfigOffset mod 4) + 4 bytes, never shorter than
 * four, and starts right behind the last original archive: unlz4() reads the
 * u32 there as another block size when the last stream is LZ4 legacy without
 * its own zero end mark, and only zero ends it cleanly, without being
 * consumed; the rest of the run is what unpack_to_rootfs() skips byte by byte
 * until it accepts A as a cpio start, which it does only where *buf == '0'
 * and this_header is a multiple of four. */
VOID
BhInitrdAssemble (
  OUT UINT8        *New,
  IN CONST UINT8   *Original,
  IN UINTN         OriginalSize,
  IN UINTN         BootconfigOffset,
  IN CONST UINT8   *A,
  IN UINTN         SizeA,
  IN CONST UINT8   *B,
  IN UINTN         SizeB
  );

#endif /* __BH_INITRD_H__ */
