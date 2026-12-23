/** @file
 *  newc cpio writer and streaming reader for BootHookApp.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>

#include "BhCpio.h"
#include "BhUtil.h"

#define HEADER_SIZE  110

/* reader states */
#define ST_RESET  0
#define ST_HDR    1
#define ST_NAME   2
#define ST_BODY   3
#define ST_PAD    4

/* ---- header text ---- */

STATIC
UINT32
BhParseHex8 (
  IN CONST CHAR8  *S
  )
{
  UINT32  Value = 0;
  UINTN   Index;

  for (Index = 0; Index < 8; Index++) {
    CHAR8   C = S[Index];
    UINT32  Digit;

    if (C >= '0' && C <= '9') {
      Digit = (UINT32)(C - '0');
    } else if (C >= 'a' && C <= 'f') {
      Digit = (UINT32)(C - 'a' + 10);
    } else if (C >= 'A' && C <= 'F') {
      Digit = (UINT32)(C - 'A' + 10);
    } else {
      /* Linux stops at the first non-hex digit; so do we. */
      break;
    }
    Value = (Value << 4) | Digit;
  }
  return Value;
}

STATIC
VOID
BhWriteHex8 (
  OUT CHAR8  *S,
  IN UINT32  Value
  )
{
  INT32  Index;

  for (Index = 7; Index >= 0; Index--) {
    UINT32  Digit = Value & 0xF;

    S[Index] = (CHAR8)((Digit < 10) ? ('0' + Digit) : ('a' + Digit - 10));
    Value >>= 4;
  }
}

/* ---- writer ---- */

STATIC
BOOLEAN
BhWriterReserve (
  IN OUT BH_CPIO_WRITER  *W,
  IN UINTN               Extra
  )
{
  UINTN  Need = W->Size + Extra;
  UINTN  Capacity;
  UINT8 *Data;

  if (Need <= W->Capacity) {
    return TRUE;
  }
  Capacity = (W->Capacity != 0) ? W->Capacity * 2 : 4096;
  while (Capacity < Need) {
    Capacity *= 2;
  }
  Data = AllocatePool (Capacity);
  if (Data == NULL) {
    W->Failed = TRUE;
    return FALSE;
  }
  if (W->Data != NULL) {
    CopyMem (Data, W->Data, W->Size);
    FreePool (W->Data);
  }
  W->Data = Data;
  W->Capacity = Capacity;
  return TRUE;
}

STATIC
VOID
BhWriterPad (
  IN OUT BH_CPIO_WRITER  *W,
  IN UINTN               Until
  )
{
  SetMem (&W->Data[W->Size], Until - W->Size, 0);
  W->Size = Until;
}

VOID
BhCpioWriterInit (
  OUT BH_CPIO_WRITER  *W
  )
{
  SetMem (W, sizeof (*W), 0);
  W->NextIno = 1;
}

STATIC
VOID
BhWriterEntry (
  IN OUT BH_CPIO_WRITER  *W,
  IN UINT32              Ino,
  IN CONST CHAR8         *Name,
  IN UINT32              Mode,
  IN UINT32              Uid,
  IN UINT32              Gid,
  IN UINT32              Nlink,
  IN CONST VOID          *Data OPTIONAL,
  IN UINT32              DataSize
  )
{
  UINTN   NameLen = BhStrLen (Name) + 1;
  UINTN   NameField;
  UINTN   Start;
  UINT32  Fields[13];     /* the thirteenth is the checksum, unused by newc */
  UINTN   Index;

  if (W->Failed || NameLen - 1 > BH_CPIO_NAME_MAX) {
    W->Failed = TRUE;
    return;
  }
  NameField = BH_CPIO_N_ALIGN (NameLen);
  /* header + name field + body + at most 3 bytes of padding */
  if (!BhWriterReserve (W, HEADER_SIZE + NameField + DataSize + 3)) {
    return;
  }
  Start = W->Size;

  Fields[0] = Ino;
  Fields[1] = Mode;
  Fields[2] = Uid;
  Fields[3] = Gid;
  Fields[4] = Nlink;
  Fields[5] = 0;
  Fields[6] = DataSize;
  Fields[7] = 0;
  Fields[8] = 0;
  Fields[9] = 0;
  Fields[10] = 0;
  Fields[11] = (UINT32)NameLen;
  Fields[12] = 0;

  CopyMem (&W->Data[W->Size], "070701", 6);
  W->Size += 6;
  for (Index = 0; Index < 13; Index++) {
    BhWriteHex8 ((CHAR8 *)&W->Data[W->Size], Fields[Index]);
    W->Size += 8;
  }
  CopyMem (&W->Data[W->Size], Name, NameLen);
  SetMem (&W->Data[W->Size + NameLen], NameField - NameLen, 0);
  W->Size += NameField;
  if (DataSize != 0) {
    CopyMem (&W->Data[W->Size], Data, DataSize);
    W->Size += DataSize;
  }
  BhWriterPad (W, (Start + HEADER_SIZE + NameField + DataSize + 3) & ~(UINTN)3);
}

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
  )
{
  BhWriterEntry (W, W->NextIno++, Name, Mode, Uid, Gid, Nlink, Data, DataSize);
}

VOID
BhCpioWriterFinish (
  IN OUT BH_CPIO_WRITER  *W
  )
{
  /* inode 0, as every cpio implementation writes it */
  BhWriterEntry (W, 0, "TRAILER!!!", 0, 0, 0, 1, NULL, 0);
  if (W->Failed) {
    return;
  }
  if (!BhWriterReserve (W, 3)) {
    return;
  }
  BhWriterPad (W, (W->Size + 3) & ~(UINTN)3);
}

VOID
BhCpioWriterFree (
  IN OUT BH_CPIO_WRITER  *W
  )
{
  if (W->Data != NULL) {
    FreePool (W->Data);
  }
  W->Data = NULL;
  W->Size = 0;
  W->Capacity = 0;
}

/* ---- reader ---- */

VOID
BhCpioReaderInit (
  OUT BH_CPIO_READER   *R,
  IN  BH_CPIO_WANT_FN  Want OPTIONAL,
  IN  BH_CPIO_ENTRY_FN Entry OPTIONAL,
  IN  VOID            *Ctx OPTIONAL
  )
{
  SetMem (R, sizeof (*R), 0);
  R->State = ST_RESET;
  R->Want = Want;
  R->Entry = Entry;
  R->Ctx = Ctx;
}

BOOLEAN
BhCpioReaderAtRest (
  IN CONST BH_CPIO_READER  *R
  )
{
  return (BOOLEAN)(R->State == ST_RESET);
}

CONST CHAR8 *
BhCpioNormalizeName (
  IN CONST CHAR8  *Name
  )
{
  while (Name[0] == '/' || (Name[0] == '.' && Name[1] == '/')) {
    Name++;
  }
  return Name;
}

STATIC
VOID
BhReaderRelease (
  IN OUT BH_CPIO_READER  *R
  )
{
  if (R->Body != NULL) {
    FreePool (R->Body);
    R->Body = NULL;
  }
  R->BodySize = 0;
  R->Capture = FALSE;
}

/* Parses Raw[] and sets up the name field. */
STATIC
BOOLEAN
BhReaderHeader (
  IN OUT BH_CPIO_READER  *R
  )
{
  UINT32  Values[12];
  UINTN   Index;
  UINT32  NameLen;
  UINT32  BodyLen;

  R->EntryStart = R->Offset - HEADER_SIZE;
  if (CompareMem (R->Raw, "070701", 6) != 0 &&
      CompareMem (R->Raw, "070702", 6) != 0) {
    return FALSE;
  }
  for (Index = 0; Index < 12; Index++) {
    Values[Index] = BhParseHex8 ((CONST CHAR8 *)&R->Raw[6 + Index * 8]);
  }
  NameLen = Values[11];
  BodyLen = Values[6];
  if (NameLen == 0) {
    return FALSE;
  }
  R->NextHeader = R->Offset + BH_CPIO_N_ALIGN (NameLen) + BodyLen;
  R->NextHeader = (R->NextHeader + 3) & ~(UINT64)3;
  if (NameLen > BH_CPIO_NAME_MAX) {
    /* Too long for our buffer (and for PATH_MAX): Linux skips such an entry
     * without looking at it, so it can never be the /init we are after. */
    R->Remaining = (UINT32)(R->NextHeader - R->Offset);
    R->State = ST_PAD;
    return TRUE;
  }

  R->Hdr.Ino = Values[0];
  R->Hdr.Mode = Values[1];
  R->Hdr.Uid = Values[2];
  R->Hdr.Gid = Values[3];
  R->Hdr.Nlink = Values[4];
  R->Hdr.Mtime = Values[5];
  R->Hdr.FileSize = BodyLen;
  R->Hdr.DevMajor = Values[7];
  R->Hdr.DevMinor = Values[8];
  R->Hdr.RdevMajor = Values[9];
  R->Hdr.RdevMinor = Values[10];
  R->Hdr.NameSize = NameLen;

  R->Remaining = BH_CPIO_N_ALIGN (NameLen);
  R->Filled = 0;
  R->State = ST_NAME;
  return TRUE;
}

/* The name is complete: either the trailer, or hand the entry to the caller. */
STATIC
BOOLEAN
BhReaderName (
  IN OUT BH_CPIO_READER  *R
  )
{
  if (R->Name[R->Hdr.NameSize - 1] != '\0') {
    return FALSE;     /* "initramfs name without nulterm" */
  }
  if (BhStrEq (R->Name, "TRAILER!!!")) {
    R->State = ST_PAD;
    R->Remaining = (UINT32)(R->NextHeader - R->Offset);
    return TRUE;
  }
  R->Capture = FALSE;
  if (R->Want != NULL) {
    R->Capture = (BOOLEAN)(R->Want (R->Ctx, R->Name, &R->Hdr) == BhCpioWantBody);
  }
  if (R->Capture && R->Hdr.FileSize != 0) {
    R->Body = AllocatePool (R->Hdr.FileSize);
    if (R->Body == NULL) {
      return FALSE;
    }
  }
  R->BodySize = 0;
  R->Remaining = R->Hdr.FileSize;
  R->State = ST_BODY;
  return TRUE;
}

STATIC
BOOLEAN
BhReaderBody (
  IN OUT BH_CPIO_READER  *R
  )
{
  BOOLEAN  KeepGoing = TRUE;

  if (R->Entry != NULL) {
    KeepGoing = R->Entry (R->Ctx, R->Name, &R->Hdr, R->Capture ? R->Body : NULL);
  }
  BhReaderRelease (R);
  if (!KeepGoing) {
    return FALSE;
  }
  R->Remaining = (UINT32)(R->NextHeader - R->Offset);
  R->State = ST_PAD;
  return TRUE;
}

BOOLEAN
BhCpioReaderFeed (
  IN OUT BH_CPIO_READER  *R,
  IN CONST UINT8         *Data,
  IN UINTN               Len,
  OUT UINTN              *Consumed
  )
{
  CONST UINT8  *At = Data;
  UINTN        Left = Len;

  while (Left != 0 && !R->Failed) {
    UINTN  Take;

    switch (R->State) {
    case ST_RESET:
      /* do_reset(): padding is skipped, but whatever is left has to start on
       * a 4-byte boundary, counted the way Linux counts this_header. */
      while (Left != 0 && *At == 0) {
        At++;
        Left--;
        R->Offset++;
      }
      if (Left == 0) {
        break;
      }
      if ((R->Offset & 3) != 0) {
        R->Failed = TRUE;       /* "broken padding" */
      } else if (*At == '0') {
        R->State = ST_HDR;
        R->Filled = 0;
      } else {
        /* Not archive data: leave it, and the rest, to the caller. */
        goto Done;
      }
      break;

    case ST_HDR:
      Take = HEADER_SIZE - R->Filled;
      if (Take > Left) {
        Take = Left;
      }
      CopyMem (&R->Raw[R->Filled], At, Take);
      R->Filled += (UINT32)Take;
      At += Take;
      Left -= Take;
      R->Offset += Take;
      if (R->Filled == HEADER_SIZE && !BhReaderHeader (R)) {
        R->Failed = TRUE;
      }
      break;

    case ST_NAME:
      Take = R->Remaining;
      if (Take > Left) {
        Take = Left;
      }
      CopyMem (&R->Name[R->Filled], At, Take);
      R->Filled += (UINT32)Take;
      R->Remaining -= (UINT32)Take;
      At += Take;
      Left -= Take;
      R->Offset += Take;
      if (R->Remaining == 0 && !BhReaderName (R)) {
        R->Failed = TRUE;
      }
      break;

    case ST_BODY:
      Take = R->Remaining;
      if (Take > Left) {
        Take = Left;
      }
      if (R->Capture && Take != 0) {
        CopyMem (&R->Body[R->BodySize], At, Take);
        R->BodySize += Take;
      }
      R->Remaining -= (UINT32)Take;
      At += Take;
      Left -= Take;
      R->Offset += Take;
      if (R->Remaining == 0 && !BhReaderBody (R)) {
        R->Failed = TRUE;
      }
      break;

    case ST_PAD:
      Take = R->Remaining;
      if (Take > Left) {
        Take = Left;
      }
      R->Remaining -= (UINT32)Take;
      At += Take;
      Left -= Take;
      R->Offset += Take;
      if (R->Remaining == 0) {
        R->State = ST_RESET;
      }
      break;

    default:
      R->Failed = TRUE;
      break;
    }
  }

  /* Linux runs its state machine even with no input left; an empty body or a
   * padding-free entry completes here rather than at the next feed. */
  while (!R->Failed) {
    if (R->State == ST_BODY && R->Remaining == 0) {
      if (!BhReaderBody (R)) {
        R->Failed = TRUE;
      }
    } else if (R->State == ST_PAD && R->Remaining == 0) {
      R->State = ST_RESET;
    } else {
      break;
    }
  }

Done:
  *Consumed = Len - Left;
  return (BOOLEAN)!R->Failed;
}
