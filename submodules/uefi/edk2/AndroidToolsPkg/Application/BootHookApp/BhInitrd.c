/** @file
 *  initrd inspection for BootHookApp.
 *
 *  Linux hands an Android initrd to unpack_to_rootfs() as a row of separately
 *  compressed cpio archives. This walker follows the same rules segment by
 *  segment, decompresses each one and scans the output for the /init that the
 *  kernel would end up executing, without keeping anything else.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>

#include "BhCpio.h"
#include "BhInflate.h"
#include "BhInitrd.h"
#include "BhLz4.h"
#include "BhUtil.h"

/* LZ4_DEFAULT_UNCOMPRESSED_CHUNK_SIZE in lib/decompress_unlz4.c: Linux decodes
 * every legacy block into an 8 MiB window, so a bigger one fails there too. */
#define BH_LZ4_CHUNK      (8 * 1024 * 1024)
#define BH_LZ4_MAGIC      0x184C2102U
#define BH_SCAN_LIMIT     (512ULL * 1024 * 1024)
#define BH_INIT_MAX       (32 * 1024 * 1024)

typedef struct {
  BH_CPIO_READER  Reader;
  BH_INITRD_INIT *Init;
  UINT8          *Block;
  UINT64          Produced;
} BH_SCAN;

/* ---- /init collection ---- */

STATIC
BH_CPIO_WANT
ScanWant (
  IN VOID               *Ctx,
  IN CONST CHAR8        *Name,
  IN CONST BH_CPIO_HDR  *Hdr
  )
{
  if (BhStrEq (BhCpioNormalizeName (Name), "init") && Hdr->FileSize <= BH_INIT_MAX) {
    return BhCpioWantBody;
  }
  return BhCpioWantNone;
}

STATIC
BOOLEAN
ScanEntry (
  IN VOID                 *Ctx,
  IN CONST CHAR8          *Name,
  IN CONST BH_CPIO_HDR    *Hdr,
  IN CONST UINT8          *Body OPTIONAL
  )
{
  BH_SCAN     *C = Ctx;
  CONST CHAR8 *Plain = BhCpioNormalizeName (Name);
  UINT32       Type = Hdr->Mode & S_IFMT;
  UINT32       Mode;
  UINT8       *Copy = NULL;

  if (BhStrEq (Plain, "init.real") || BhStrEq (Plain, "kmod") ||
      BhStrStartsWith (Plain, "kmod/")) {
    return FALSE;      /* we add these names ourselves */
  }
  if (!BhStrEq (Plain, "init")) {
    return TRUE;
  }
  if (Type == S_IFREG) {
    if (Hdr->Nlink >= 2 && Hdr->FileSize == 0) {
      return FALSE;    /* a hardlink whose data was in an earlier entry */
    }
    Mode = S_IFREG | (Hdr->Mode & 07777U);
  } else if (Type == S_IFLNK) {
    if (Hdr->FileSize > 4096) {
      return TRUE;   /* longer than PATH_MAX: do_header() drops the entry */
    }
    Mode = S_IFLNK | 0777U;
  } else {
    return FALSE;
  }
  if (Hdr->FileSize > BH_INIT_MAX || (Hdr->FileSize != 0 && Body == NULL)) {
    return FALSE;
  }
  if (Hdr->FileSize != 0) {
    Copy = AllocatePool (Hdr->FileSize);
    if (Copy == NULL) {
      return FALSE;
    }
    CopyMem (Copy, Body, Hdr->FileSize);
  }
  if (C->Init->Body != NULL) {
    FreePool (C->Init->Body);
  }
  C->Init->Found = TRUE;
  C->Init->Mode = Mode;
  C->Init->Uid = Hdr->Uid;
  C->Init->Gid = Hdr->Gid;
  C->Init->Body = Copy;
  C->Init->BodySize = Hdr->FileSize;
  return TRUE;
}

/* Decompressed bytes of the current segment. Inside a segment Linux insists on
 * seeing whole archives and nothing else, so stopping early is an error. */
STATIC
BOOLEAN
ScanOut (
  IN VOID         *Ctx,
  IN CONST UINT8  *Data,
  IN UINTN        Len
  )
{
  BH_SCAN  *C = Ctx;
  UINTN    Used;

  C->Produced += Len;
  if (C->Produced > BH_SCAN_LIMIT) {
    return FALSE;
  }
  if (!BhCpioReaderFeed (&C->Reader, Data, Len, &Used)) {
    return FALSE;
  }
  return (BOOLEAN)(Used == Len);
}

/* ---- segments ---- */

STATIC
BOOLEAN
ScanGzip (
  IN OUT BH_SCAN   *C,
  IN CONST UINT8   *Buf,
  IN UINTN         Size,
  OUT UINTN        *Consumed
  )
{
  UINT64  OutSize;

  return BhGzipDecode (Buf, Size, Consumed, ScanOut, C, &OutSize);
}

/* Mirrors unlz4(): the 4-byte magic, then blocks of a u32 size and data. A
 * size equal to the magic is skipped, a zero size ends the stream without
 * being consumed (the four bytes are then ordinary NUL padding). */
STATIC
BOOLEAN
ScanLz4 (
  IN OUT BH_SCAN   *C,
  IN CONST UINT8   *Buf,
  IN UINTN         Size,
  OUT UINTN        *Consumed
  )
{
  UINTN  Pos;
  UINTN  Rem;
  UINTN  Chunk;
  UINTN  Out;

  if (Size < 4 || BhLe32 (Buf) != BH_LZ4_MAGIC) {
    return FALSE;
  }
  if (C->Block == NULL) {
    C->Block = AllocatePool (BH_LZ4_CHUNK);
    if (C->Block == NULL) {
      return FALSE;
    }
  }
  Pos = 4;
  Rem = Size - 4;
  for (;;) {
    if (Rem < 4) {
      break;
    }
    Chunk = BhLe32 (&Buf[Pos]);
    if (Chunk == BH_LZ4_MAGIC) {
      Pos += 4;
      Rem -= 4;
      continue;
    }
    if (Chunk == 0) {
      break;
    }
    Pos += 4;
    Rem -= 4;
    if (Chunk > Rem) {
      return FALSE;
    }
    if (!BhLz4Block (&Buf[Pos], Chunk, C->Block, BH_LZ4_CHUNK, &Out) ||
        !ScanOut (C, C->Block, Out)) {
      return FALSE;
    }
    Pos += Chunk;
    Rem -= Chunk;
    if (Rem == 0) {
      break;
    }
  }
  *Consumed = Pos;
  return TRUE;
}

/* ---- public interface ---- */

BOOLEAN
BhInitrdFindBootconfig (
  IN CONST UINT8   *Initrd,
  IN UINTN         Size,
  OUT UINTN        *BootconfigOffset
  )
{
  UINTN   Magic;
  UINTN   Header;
  UINTN   Start;
  UINTN   Left;
  UINT32  BootconfigSize;
  UINT32  Sum = 0;
  UINT32  Index;

  *BootconfigOffset = Size;
  if (Size < 12) {
    return TRUE;
  }
  /* "Since Grub may align the size of initrd to 4": look back up to 3 bytes. */
  for (Index = 0; Index < 4; Index++) {
    Magic = Size - 12 - Index;
    if (CompareMem (&Initrd[Magic], BH_INITRD_BOOTCONFIG_MAGIC, 12) == 0) {
      break;
    }
  }
  if (Index == 4) {
    return TRUE;
  }
  if (Magic < 8) {
    return FALSE;
  }
  Header = Magic - 8;
  BootconfigSize = BhLe32 (&Initrd[Header]);
  if (BootconfigSize > Header) {
    return FALSE;      /* "bootconfig size is greater than initrd size" */
  }
  Start = Header - BootconfigSize;
  /* xbc_calc_checksum(): the plain sum of the bootconfig bytes. */
  for (Left = 0; Left < BootconfigSize; Left++) {
    Sum += Initrd[Start + Left];
  }
  if (Sum != BhLe32 (&Initrd[Header + 4])) {
    return FALSE;      /* "bootconfig checksum failed" */
  }
  *BootconfigOffset = Start;
  return TRUE;
}

VOID
BhInitrdInitClear (
  IN OUT BH_INITRD_INIT  *Init
  )
{
  if (Init->Body != NULL) {
    FreePool (Init->Body);
  }
  SetMem (Init, sizeof (*Init), 0);
}

BOOLEAN
BhInitrdScan (
  IN CONST UINT8       *Initrd,
  IN UINTN             PrefixSize,
  OUT BH_INITRD_INIT   *Init
  )
{
  BH_SCAN  *C;
  BOOLEAN  Ok = FALSE;
  UINTN    Off = 0;
  UINTN    Used;

  SetMem (Init, sizeof (*Init), 0);
  C = AllocateZeroPool (sizeof (*C));
  if (C == NULL) {
    return FALSE;
  }
  BhCpioReaderInit (&C->Reader, ScanWant, ScanEntry, C);
  C->Init = Init;

  while (Off < PrefixSize) {
    UINT8  First = Initrd[Off];

    if (First == 0) {
      Off++;
      continue;
    }
    Used = 0;
    if (First == '0') {
      /* Uncompressed cpio at the top level, counted from the start of the
       * initrd. The reader stops where non-cpio data begins. */
      C->Reader.Offset = Off;
      if (!BhCpioReaderFeed (&C->Reader, &Initrd[Off], PrefixSize - Off, &Used) ||
          Used == 0) {
        goto Done;     /* misaligned archive start: "broken padding" */
      }
      Off += Used;
      continue;
    }
    /* Linux counts this_header from zero again inside a compressed archive. */
    C->Reader.Offset = 0;
    if (First == 0x1F && PrefixSize - Off >= 2 && Initrd[Off + 1] == 0x8B) {
      if (!ScanGzip (C, &Initrd[Off], PrefixSize - Off, &Used)) {
        goto Done;
      }
    } else if (First == 0x02 && PrefixSize - Off >= 2 && Initrd[Off + 1] == 0x21) {
      if (!ScanLz4 (C, &Initrd[Off], PrefixSize - Off, &Used)) {
        goto Done;
      }
    } else {
      goto Done;       /* Linux stops unpacking right here as well */
    }
    Off += Used;
    if (!BhCpioReaderAtRest (&C->Reader)) {
      goto Done;       /* "junk at the end of compressed archive" */
    }
  }
  Ok = (BOOLEAN)(BhCpioReaderAtRest (&C->Reader) && Init->Found);

Done:
  if (C->Block != NULL) {
    FreePool (C->Block);
  }
  if (C->Reader.Body != NULL) {
    FreePool (C->Reader.Body);
  }
  FreePool (C);
  if (!Ok) {
    BhInitrdInitClear (Init);
  }
  return Ok;
}

BOOLEAN
BhInitrdBuildInitReal (
  IN CONST BH_INITRD_INIT  *Init,
  OUT BH_CPIO_WRITER       *W
  )
{
  BhCpioWriterInit (W);
  BhCpioWriterAdd (W, "init.real", Init->Mode, Init->Uid, Init->Gid, 1, Init->Body,
                   (UINT32)Init->BodySize);
  BhCpioWriterFinish (W);
  return (BOOLEAN)!W->Failed;
}

/* Offset of A in the assembled initrd. The NUL run in front of it has to be
 * (4 - BootconfigOffset mod 4) + 4 bytes long, never shorter than four, and
 * the run starts right behind the last original archive: unlz4() reads the
 * u32 there as another block size when the stream has no zero end mark of
 * its own, and only zero ends it cleanly, without being consumed. The rest
 * of the run is what unpack_to_rootfs() skips byte by byte until it accepts
 * A as a cpio start, which it does only where *buf == '0' and this_header is
 * a multiple of four. */
STATIC
UINTN
BhInitrdFragmentOffset (
  IN UINTN  BootconfigOffset
  )
{
  return ((BootconfigOffset + 3) & ~(UINTN)3) + 4;
}

UINTN
BhInitrdNewSize (
  IN UINTN  OriginalSize,
  IN UINTN  BootconfigOffset,
  IN UINTN  SizeA,
  IN UINTN  SizeB
  )
{
  if (BootconfigOffset > OriginalSize || (SizeA & 3) != 0 || (SizeB & 3) != 0) {
    return 0;
  }
  return BhInitrdFragmentOffset (BootconfigOffset) + SizeA + SizeB +
         (OriginalSize - BootconfigOffset);
}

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
  )
{
  UINTN  Prefix = BhInitrdFragmentOffset (BootconfigOffset);

  /* The zeroed [BootconfigOffset, Prefix) is the NUL run described above. */
  ZeroMem (New, Prefix);
  CopyMem (New, Original, BootconfigOffset);
  CopyMem (&New[Prefix], A, SizeA);
  CopyMem (&New[Prefix + SizeA], B, SizeB);
  CopyMem (&New[Prefix + SizeA + SizeB], &Original[BootconfigOffset],
           OriginalSize - BootconfigOffset);
}
