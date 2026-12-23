/** @file
 *  newc cpio writer and streaming reader, laid out the way Linux
 *  init/initramfs.c consumes it: a 110-byte ASCII header (magic and thirteen
 *  8-digit fields), the name padded to
 *  N_ALIGN(len) = ((len + 1) & ~3) + 2 bytes, then the body padded so the next
 *  entry starts on a 4-byte boundary of this entry.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef __BH_CPIO_H__
#define __BH_CPIO_H__

#include <Uefi.h>

#define BH_CPIO_NAME_MAX  255

typedef struct {
  UINT8   *Data;
  UINTN    Size;
  UINTN    Capacity;
  UINT32   NextIno;
  BOOLEAN  Failed;
} BH_CPIO_WRITER;

typedef struct {
  UINT32  Ino;
  UINT32  Mode;
  UINT32  Uid;
  UINT32  Gid;
  UINT32  Nlink;
  UINT32  Mtime;
  UINT32  FileSize;
  UINT32  DevMajor;
  UINT32  DevMinor;
  UINT32  RdevMajor;
  UINT32  RdevMinor;
  UINT32  NameSize;
} BH_CPIO_HDR;

typedef enum {
  BhCpioWantNone = 0,
  BhCpioWantBody = 1
} BH_CPIO_WANT;

/* Called once the name of an entry is known; asks whether its body is wanted. */
typedef
BH_CPIO_WANT
(*BH_CPIO_WANT_FN) (
  IN VOID                 *Ctx,
  IN CONST CHAR8          *Name,
  IN CONST BH_CPIO_HDR    *Hdr
  );

/* Called when the entry is complete. Body is NULL unless it was asked for and
 * the entry has content; the NUL terminator of a symlink target is part of it. */
typedef
BOOLEAN
(*BH_CPIO_ENTRY_FN) (
  IN VOID                 *Ctx,
  IN CONST CHAR8          *Name,
  IN CONST BH_CPIO_HDR    *Hdr,
  IN CONST UINT8          *Body OPTIONAL
  );

typedef struct {
  BH_CPIO_WANT_FN   Want;
  BH_CPIO_ENTRY_FN  Entry;
  VOID             *Ctx;
  UINT32            State;
  UINT64            Offset;      /* position of the next byte, as Linux counts it
                                   * (settable before a feed, see BhCpioReaderFeed) */
  UINT64            EntryStart;
  UINT64            NextHeader;
  UINT32            Remaining;   /* bytes left in the name / body / pad field */
  UINT32            Filled;
  BOOLEAN           Capture;
  BOOLEAN           Failed;
  UINT8             Raw[110];
  BH_CPIO_HDR       Hdr;
  CHAR8             Name[BH_CPIO_NAME_MAX + 8];
  UINT8            *Body;
  UINTN             BodySize;
} BH_CPIO_READER;

/* ---- writer ---- */

VOID
BhCpioWriterInit (
  OUT BH_CPIO_WRITER  *W
  );

/* Appends one entry. Data may be NULL when DataSize is 0. */
VOID
BhCpioWriterAdd (
  IN OUT BH_CPIO_WRITER  *W,
  IN CONST CHAR8         *Name,
  IN UINT32              Mode,
  IN UINT32              Uid,
  IN UINT32              Gid,
  IN UINT32              Nlink,
  IN CONST VOID          *Data OPTIONAL,
  IN UINT32              DataSize
  );

/* Appends TRAILER!!! and pads the archive to a 4-byte boundary. */
VOID
BhCpioWriterFinish (
  IN OUT BH_CPIO_WRITER  *W
  );

VOID
BhCpioWriterFree (
  IN OUT BH_CPIO_WRITER  *W
  );

/* ---- reader ---- */

VOID
BhCpioReaderInit (
  OUT BH_CPIO_READER   *R,
  IN  BH_CPIO_WANT_FN  Want OPTIONAL,
  IN  BH_CPIO_ENTRY_FN Entry OPTIONAL,
  IN  VOID            *Ctx OPTIONAL
  );

/* Feeds bytes and reports how many were taken. Returns FALSE once the reader
 * has failed. In the resting state it stops in front of a byte that is neither
 * padding nor an archive start and leaves it to the caller, which is where
 * Linux hands control back to unpack_to_rootfs().
 *
 * Padding is only allowed to end on a 4-byte boundary of R->Offset, the way
 * do_reset() insists on "this_header". Offset starts at 0, which is how Linux
 * counts bytes inside a compressed archive; a caller feeding an archive that
 * sits at some offset of a larger buffer sets Offset to that position first. */
BOOLEAN
BhCpioReaderFeed (
  IN OUT BH_CPIO_READER  *R,
  IN CONST UINT8         *Data,
  IN UINTN               Len,
  OUT UINTN              *Consumed
  );

/* TRUE when every archive seen so far is closed (Linux state "Reset"). */
BOOLEAN
BhCpioReaderAtRest (
  IN CONST BH_CPIO_READER  *R
  );

/* Drops a leading '/' and any number of leading "./" from an entry name. */
CONST CHAR8 *
BhCpioNormalizeName (
  IN CONST CHAR8  *Name
  );

#endif /* __BH_CPIO_H__ */
