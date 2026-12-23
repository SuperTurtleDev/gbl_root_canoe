/** @file
 *  LZ4 block decoder for BootHookApp.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef __BH_LZ4_H__
#define __BH_LZ4_H__

#include <Uefi.h>

/* Decodes one LZ4 block (the units the legacy container is made of) into Dst.
 * Every length is bounds checked; Produced is the number of bytes written. */
BOOLEAN
BhLz4Block (
  IN CONST UINT8   *Src,
  IN UINTN         SrcSize,
  OUT UINT8        *Dst,
  IN UINTN         DstCapacity,
  OUT UINTN        *Produced
  );

#endif /* __BH_LZ4_H__ */
