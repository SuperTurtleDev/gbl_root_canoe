/** @file
 *  Small freestanding helpers shared by the BootHookApp core modules.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef __BH_UTIL_H__
#define __BH_UTIL_H__

#include <Uefi.h>
#include <Library/BaseMemoryLib.h>

#define S_IFMT    0170000U
#define S_IFREG   0100000U
#define S_IFLNK   0120000U
#define S_IFDIR   0040000U

#define BH_PAGE_4K  4096

/* Length of the name field of a cpio newc entry, as Linux pads it. */
#define BH_CPIO_N_ALIGN(len)  ((((len) + 1) & ~3U) + 2)

STATIC inline UINT16 BhLe16 (IN CONST UINT8 *P)
{
  return (UINT16)((UINT16)P[0] | ((UINT16)P[1] << 8));
}

STATIC inline UINT32 BhLe32 (IN CONST UINT8 *P)
{
  return (UINT32)P[0] | ((UINT32)P[1] << 8) | ((UINT32)P[2] << 16) |
         ((UINT32)P[3] << 24);
}

STATIC inline UINT32 BhBe32 (IN CONST UINT8 *P)
{
  return ((UINT32)P[0] << 24) | ((UINT32)P[1] << 16) | ((UINT32)P[2] << 8) |
         (UINT32)P[3];
}

/* 64-bit big-endian value made of Count 32-bit cells (a flattened device tree
 * integer with Count == 1 or 2). */
STATIC inline UINT64 BhBeCells (IN CONST UINT8 *P, IN UINTN Count)
{
  UINT64  Value = 0;
  UINTN   Index;

  for (Index = 0; Index < Count; Index++) {
    Value = (Value << 32) | BhBe32 (&P[Index * 4]);
  }
  return Value;
}

STATIC inline UINTN BhStrLen (IN CONST CHAR8 *S)
{
  CONST CHAR8  *End = S;

  while (*End != '\0') {
    End++;
  }
  return (UINTN)(End - S);
}

STATIC inline BOOLEAN BhStrEq (IN CONST CHAR8 *A, IN CONST CHAR8 *B)
{
  while (*A != '\0' && *A == *B) {
    A++;
    B++;
  }
  return (BOOLEAN)(*A == *B);
}

STATIC inline BOOLEAN BhStrStartsWith (
  IN CONST CHAR8  *S,
  IN CONST CHAR8  *Prefix
  )
{
  return (BOOLEAN)(CompareMem (S, Prefix, BhStrLen (Prefix)) == 0);
}

STATIC inline BOOLEAN BhStrEndsWith (
  IN CONST CHAR8  *S,
  IN CONST CHAR8  *Suffix
  )
{
  UINTN  Len = BhStrLen (S);
  UINTN  Tail = BhStrLen (Suffix);

  return (BOOLEAN)(Len >= Tail && CompareMem (&S[Len - Tail], Suffix, Tail) == 0);
}

#endif /* __BH_UTIL_H__ */
