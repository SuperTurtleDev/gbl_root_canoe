/** @file
 *  LZ4 block decoder for BootHookApp.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#include <Uefi.h>
#include <Library/BaseMemoryLib.h>

#include "BhLz4.h"

#define LZ4_RUN_MASK  15
#define LZ4_MINMATCH  4

/* Extended length: a run of 255 bytes ends in one byte below 255. */
STATIC
BOOLEAN
BhReadLength (
  IN OUT CONST UINT8  **Ip,
  IN CONST UINT8      *Iend,
  IN OUT UINTN        *Len
  )
{
  UINT8  S;

  do {
    if (*Ip >= Iend) {
      return FALSE;
    }
    S = *(*Ip)++;
    *Len += S;
  } while (S == 255);
  return TRUE;
}

BOOLEAN
BhLz4Block (
  IN CONST UINT8   *Src,
  IN UINTN         SrcSize,
  OUT UINT8        *Dst,
  IN UINTN         DstCapacity,
  OUT UINTN        *Produced
  )
{
  CONST UINT8  *Ip = Src;
  CONST UINT8  *Iend = Src + SrcSize;
  UINT8        *Op = Dst;
  UINT8        *Oend = Dst + DstCapacity;

  if (SrcSize == 0 || Dst == NULL) {
    return FALSE;
  }
  for (;;) {
    UINT8   Token;
    UINTN   Len;
    UINTN   Offset;
    UINT8  *Match;

    if (Ip >= Iend) {
      return FALSE;
    }
    Token = *Ip++;

    /* literals */
    Len = (UINTN)(Token >> 4);
    if (Len == LZ4_RUN_MASK && !BhReadLength (&Ip, Iend, &Len)) {
      return FALSE;
    }
    if ((UINTN)(Iend - Ip) < Len || (UINTN)(Oend - Op) < Len) {
      return FALSE;
    }
    CopyMem (Op, Ip, Len);
    Op += Len;
    Ip += Len;

    /* The last sequence carries literals only. */
    if (Ip == Iend) {
      break;
    }

    /* match */
    if (Iend - Ip < 2) {
      return FALSE;
    }
    Offset = (UINTN)Ip[0] | ((UINTN)Ip[1] << 8);
    Ip += 2;
    if (Offset == 0 || (UINTN)(Op - Dst) < Offset) {
      return FALSE;
    }
    Len = (UINTN)(Token & LZ4_RUN_MASK);
    if (Len == LZ4_RUN_MASK && !BhReadLength (&Ip, Iend, &Len)) {
      return FALSE;
    }
    Len += LZ4_MINMATCH;
    if ((UINTN)(Oend - Op) < Len) {
      return FALSE;
    }
    Match = Op - Offset;
    /* Once the distance is 16 or more a bulk copy cannot overlap itself. */
    while (Len >= 16 && Offset >= 16) {
      CopyMem (Op, Match, 16);
      Op += 16;
      Match += 16;
      Len -= 16;
    }
    while (Len-- != 0) {
      *Op++ = *Match++;
    }
  }

  *Produced = (UINTN)(Op - Dst);
  return TRUE;
}
