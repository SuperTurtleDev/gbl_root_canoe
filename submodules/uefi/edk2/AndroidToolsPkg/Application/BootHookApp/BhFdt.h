/** @file
 *  The device tree the ABL hands to Linux, for BootHookApp.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef __BH_FDT_H__
#define __BH_FDT_H__

#include <Uefi.h>

typedef struct {
  UINT64  Start;
  UINT64  End;
} BH_INITRD_RANGE;

/* Finds the tree the ABL prepared for the kernel it is about to start and
 *  reports the initrd /chosen points at. NULL when there is no such tree:
 *  the ABL is not booting Linux, or the tree cannot be told apart. */
VOID *
BhFdtLocate (
  OUT BH_INITRD_RANGE  *Range
  );

/* Makes /chosen name [Start, End) as the initrd. The tree stays where it is
 *  and never grows, so what the ABL reserved for it is always enough. */
BOOLEAN
BhFdtSetInitrd (
  IN VOID              *Fdt,
  IN UINT64            Start,
  IN UINT64            End
  );

#endif /* __BH_FDT_H__ */
