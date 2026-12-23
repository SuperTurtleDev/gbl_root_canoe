/** @file
 *  gzip / raw DEFLATE (RFC 1951, RFC 1952) decoder for BootHookApp.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef __BH_INFLATE_H__
#define __BH_INFLATE_H__

#include <Uefi.h>

/* Streams output as it is produced; must return FALSE to abort. */
typedef
BOOLEAN
(*BH_INFLATE_OUT_FN) (
  IN VOID         *Ctx,
  IN CONST UINT8  *Data,
  IN UINTN        Len
  );

/* Decodes one raw DEFLATE stream starting at In[Start]. On success *End is the
 * first byte after the stream and *OutSize the number of bytes produced. */
BOOLEAN
BhInflateRaw (
  IN CONST UINT8          *In,
  IN UINTN                InSize,
  IN UINTN                Start,
  OUT UINTN               *End,
  IN BH_INFLATE_OUT_FN    Out,
  IN VOID                 *Ctx,
  OUT UINT64              *OutSize
  );

/* Decodes one gzip member starting at In[0], checking its header layout and
 * ISIZE trailer the way Linux's initramfs path consumes it. */
BOOLEAN
BhGzipDecode (
  IN CONST UINT8          *In,
  IN UINTN                InSize,
  OUT UINTN               *Consumed,
  IN BH_INFLATE_OUT_FN    Out,
  IN VOID                 *Ctx,
  OUT UINT64              *OutSize
  );

#endif /* __BH_INFLATE_H__ */
