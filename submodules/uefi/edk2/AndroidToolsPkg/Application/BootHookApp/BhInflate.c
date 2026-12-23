/** @file
 *  gzip / raw DEFLATE decoder for BootHookApp.
 *
 *  Huffman codes are decoded through flat tables indexed by the next 15 input
 *  bits, so each code costs one load. Output streams through a window that
 *  always keeps the last 32 KiB for match copies, so memory use is fixed.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>

#include "BhInflate.h"

#define BH_BITS_MAX   15
#define BH_HIST       32768
#define BH_CHUNK      65536
#define BH_WINDOW     (BH_HIST + BH_CHUNK)
#define BH_OUT_LIMIT  (512ULL * 1024 * 1024)

/* table entry: bits 15..12 code length, bits 11..0 symbol; 0 is unused */
#define BH_ENTRY(len, sym)  (UINT16)(((len) << 12) | (sym))
#define BH_ENTRY_LEN(e)     ((UINT32)(e) >> 12)
#define BH_ENTRY_SYM(e)     ((UINT32)(e) & 0xFFF)

typedef struct {
  CONST UINT8        *In;
  UINTN               InSize;
  UINTN               InPos;
  UINTN               Start;
  UINT64              BitBuf;
  UINT32              BitCnt;
  UINT64              BitTotal;   /* 8 * bytes taken from the input so far */
  UINT16             *Lit;
  UINT16             *Dist;
  UINT8               Lengths[288 + 32];
  UINT8               Win[BH_WINDOW];
  UINTN               WinLen;
  UINT64              OutTotal;
  BH_INFLATE_OUT_FN   Out;
  VOID               *Ctx;
  BOOLEAN             Failed;
} BH_INFL;

STATIC CONST UINT8  mLenExtra[29] = {
  0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
STATIC CONST UINT16  mLenBase[29] = {
  3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115,
  131, 163, 195, 227, 258
};
STATIC CONST UINT8  mDistExtra[30] = {
  0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12,
  13, 13
};
STATIC CONST UINT16  mDistBase[30] = {
  1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537,
  2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
STATIC CONST UINT8  mClOrder[19] = {
  16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
};

STATIC
UINT32
BhLe32 (
  IN CONST UINT8  *P
  )
{
  return (UINT32)P[0] | ((UINT32)P[1] << 8) | ((UINT32)P[2] << 16) |
         ((UINT32)P[3] << 24);
}

/* ---- bit input ---- */

STATIC
VOID
BhRefill (
  IN OUT BH_INFL  *S
  )
{
  while (S->BitCnt <= 32 && S->InPos + 4 <= S->InSize) {
    S->BitBuf |= (UINT64)BhLe32 (&S->In[S->InPos]) << S->BitCnt;
    S->BitCnt += 32;
    S->BitTotal += 32;
    S->InPos += 4;
  }
  while (S->BitCnt <= 56 && S->InPos < S->InSize) {
    S->BitBuf |= (UINT64)S->In[S->InPos] << S->BitCnt;
    S->BitCnt += 8;
    S->BitTotal += 8;
    S->InPos++;
  }
}

/* Takes the next n bits (1 <= n <= 16), LSB first. Sets Failed when short. */
STATIC
UINT32
BhNeed (
  IN OUT BH_INFL  *S,
  IN UINT32       n
  )
{
  UINT32  Value;

  BhRefill (S);
  if (S->BitCnt < n) {
    S->Failed = TRUE;
    return 0;
  }
  Value = (UINT32)(S->BitBuf & ((1ULL << n) - 1));
  S->BitBuf >>= n;
  S->BitCnt -= n;
  return Value;
}

STATIC
INT32
BhDecode (
  IN OUT BH_INFL     *S,
  IN CONST UINT16    *Table,
  IN UINT32          Bits
  )
{
  UINT16  Entry;
  UINT32  Len;

  BhRefill (S);
  Entry = Table[S->BitBuf & ((1ULL << Bits) - 1)];
  Len = BH_ENTRY_LEN (Entry);
  if (Len == 0 || Len > S->BitCnt) {
    S->Failed = TRUE;
    return -1;
  }
  S->BitBuf >>= Len;
  S->BitCnt -= Len;
  return (INT32)BH_ENTRY_SYM (Entry);
}

/* ---- Huffman tables ---- */

STATIC
UINT32
BhReverse (
  IN UINT32  Code,
  IN UINT32  Len
  )
{
  UINT32  Rev = 0;

  while (Len-- != 0) {
    Rev = (Rev << 1) | (Code & 1);
    Code >>= 1;
  }
  return Rev;
}

/* Fills a 2^Bits entry table; rejects codes longer than Bits and
 * over-subscribed sets. Incomplete sets stay allowed, their gaps read as 0. */
STATIC
BOOLEAN
BhBuild (
  OUT UINT16       *Table,
  IN UINT32        Bits,
  IN CONST UINT8   *Lengths,
  IN UINTN         Count
  )
{
  UINT16  Counts[BH_BITS_MAX + 1];
  UINT16  Next[BH_BITS_MAX + 1];
  UINT32  Left = 1;
  UINT32  Code = 0;
  UINT32  Bit;
  UINTN   Index;

  SetMem (Table, (UINTN)sizeof (UINT16) << Bits, 0);
  SetMem (Counts, sizeof (Counts), 0);
  SetMem (Next, sizeof (Next), 0);
  for (Index = 0; Index < Count; Index++) {
    if (Lengths[Index] > Bits) {
      return FALSE;
    }
    Counts[Lengths[Index]]++;
  }
  Counts[0] = 0;
  for (Bit = 1; Bit <= Bits; Bit++) {
    Left = Left * 2 - Counts[Bit];
    if (Left > 0x7FFFFFFF) {
      return FALSE;
    }
    Next[Bit] = (UINT16)Code;
    Code = (Code + Counts[Bit]) << 1;
  }
  for (Index = 0; Index < Count; Index++) {
    UINT32  Len = Lengths[Index];
    UINT32  Step;
    UINT32  Fill;

    if (Len == 0) {
      continue;
    }
    Step = 1UL << Len;
    for (Fill = BhReverse (Next[Len]++, Len); Fill < (1UL << Bits); Fill += Step) {
      Table[Fill] = BH_ENTRY (Len, Index);
    }
  }
  return TRUE;
}

STATIC
BOOLEAN
BhBuildFixed (
  IN OUT BH_INFL  *S
  )
{
  UINTN  Index;

  for (Index = 0; Index < 144; Index++) {
    S->Lengths[Index] = 8;
  }
  for (; Index < 256; Index++) {
    S->Lengths[Index] = 9;
  }
  for (; Index < 280; Index++) {
    S->Lengths[Index] = 7;
  }
  for (; Index < 288; Index++) {
    S->Lengths[Index] = 8;
  }
  if (!BhBuild (S->Lit, BH_BITS_MAX, S->Lengths, 288)) {
    return FALSE;
  }
  SetMem (S->Lengths, 32, 5);
  return BhBuild (S->Dist, BH_BITS_MAX, S->Lengths, 32);
}

/* ---- output window ---- */

STATIC
BOOLEAN
BhFlush (
  IN OUT BH_INFL  *S
  )
{
  if (!S->Out (S->Ctx, S->Win, BH_CHUNK)) {
    S->Failed = TRUE;
    return FALSE;
  }
  CopyMem (S->Win, S->Win + BH_CHUNK, S->WinLen - BH_CHUNK);
  S->WinLen -= BH_CHUNK;
  return TRUE;
}

STATIC
BOOLEAN
BhAccount (
  IN OUT BH_INFL  *S,
  IN UINTN        Produced
  )
{
  S->OutTotal += Produced;
  if (S->OutTotal > BH_OUT_LIMIT) {
    S->Failed = TRUE;
    return FALSE;
  }
  return TRUE;
}

#define BH_PUT(S, Byte)                                                          \
  do {                                                                           \
    (S)->Win[(S)->WinLen++] = (UINT8)(Byte);                                     \
    if (!BhAccount (S, 1)) {                                                     \
      return FALSE;                                                              \
    }                                                                            \
    if ((S)->WinLen == BH_WINDOW && !BhFlush (S)) {                              \
      return FALSE;                                                              \
    }                                                                            \
  } while (0)

STATIC
BOOLEAN
BhPutBytes (
  IN OUT BH_INFL   *S,
  IN CONST UINT8   *Src,
  IN UINTN         Len
  )
{
  while (Len != 0) {
    UINTN  Take = BH_WINDOW - S->WinLen;

    if (Take > Len) {
      Take = Len;
    }
    CopyMem (&S->Win[S->WinLen], Src, Take);
    S->WinLen += Take;
    Src += Take;
    Len -= Take;
    if (!BhAccount (S, Take)) {
      return FALSE;
    }
    if (S->WinLen == BH_WINDOW && !BhFlush (S)) {
      return FALSE;
    }
  }
  return TRUE;
}

/* From always trails WinLen by exactly Dist, so the copy may overlap. */
STATIC
BOOLEAN
BhCopyMatch (
  IN OUT BH_INFL  *S,
  IN UINTN        Dist,
  IN UINTN        Len
  )
{
  UINTN  From = S->WinLen - Dist;
  UINTN  Done = 0;

  while (Len != 0) {
    UINTN  Take = BH_WINDOW - S->WinLen;

    if (Take > Len) {
      Take = Len;
    }
    /* A 16-byte bulk copy does not overlap itself once the distance allows. */
    while (Take >= 16 && Dist >= 16) {
      CopyMem (&S->Win[S->WinLen], &S->Win[From], 16);
      S->WinLen += 16;
      From += 16;
      Len -= 16;
      Take -= 16;
      Done += 16;
    }
    while (Take != 0) {
      S->Win[S->WinLen] = S->Win[From];
      S->WinLen++;
      From++;
      Len--;
      Take--;
      Done++;
    }
    if (!BhAccount (S, Done)) {
      return FALSE;
    }
    Done = 0;
    if (S->WinLen == BH_WINDOW) {
      if (!BhFlush (S)) {
        return FALSE;
      }
      From -= BH_CHUNK;
    }
  }
  return TRUE;
}

/* ---- blocks ---- */

STATIC
BOOLEAN
BhBlockStored (
  IN OUT BH_INFL  *S
  )
{
  UINTN  Drop;
  UINTN  Len;
  UINTN  NLen;
  UINTN  SrcByte;

  /* Skips to the next byte boundary: the header is not a whole number of
   * bytes, LEN and NLEN start on one. */
  Drop = (UINTN)(-(INTN)(S->BitTotal - S->BitCnt)) & 7;
  S->BitBuf >>= Drop;
  S->BitCnt -= (UINT32)Drop;

  Len = BhNeed (S, 16);
  NLen = BhNeed (S, 16);
  if (S->Failed || (Len ^ 0xFFFF) != NLen) {
    return FALSE;
  }
  SrcByte = S->Start + ((S->BitTotal - S->BitCnt) >> 3);
  if (SrcByte + Len > S->InSize) {
    return FALSE;
  }
  /* Up to 8 input bytes may already sit in the bit buffer; they come first. */
  while (Len != 0 && S->BitCnt != 0) {
    BH_PUT (S, S->BitBuf & 0xFF);
    S->BitBuf >>= 8;
    S->BitCnt -= 8;
    Len--;
  }
  if (Len != 0) {
    if (!BhPutBytes (S, &S->In[S->InPos], Len)) {
      return FALSE;
    }
    S->InPos += Len;
    S->BitTotal += Len * 8;
  }
  return TRUE;
}

STATIC
BOOLEAN
BhBlockCodes (
  IN OUT BH_INFL  *S
  )
{
  for (;;) {
    INT32  Sym = BhDecode (S, S->Lit, BH_BITS_MAX);

    if (Sym < 0) {
      return FALSE;
    }
    if (Sym < 256) {
      BH_PUT (S, Sym);
    } else if (Sym == 256) {
      return TRUE;
    } else {
      UINT32  Len;
      UINT32  Extra;
      UINT32  Dist;
      INT32   DSym;

      if (Sym > 285) {
        return FALSE;
      }
      Sym -= 257;
      Len = mLenBase[Sym];
      Extra = mLenExtra[Sym];
      if (Extra != 0) {
        Len += BhNeed (S, Extra);
      }
      if (S->Failed) {
        return FALSE;
      }
      DSym = BhDecode (S, S->Dist, BH_BITS_MAX);
      if (DSym < 0 || DSym > 29) {
        return FALSE;
      }
      Dist = mDistBase[DSym];
      Extra = mDistExtra[DSym];
      if (Extra != 0) {
        Dist += BhNeed (S, Extra);
      }
      if (S->Failed || Dist > S->WinLen || Dist > BH_HIST) {
        return FALSE;
      }
      if (!BhCopyMatch (S, Dist, Len)) {
        return FALSE;
      }
    }
  }
}

STATIC
BOOLEAN
BhBlockDynamic (
  IN OUT BH_INFL  *S
  )
{
  UINT16  ClTable[128];
  UINT8   ClLens[19];
  UINT32  Hlit;
  UINT32  Hdist;
  UINT32  Hclen;
  UINT32  Total;
  UINT32  Index;

  Hlit = BhNeed (S, 5) + 257;
  Hdist = BhNeed (S, 5) + 1;
  Hclen = BhNeed (S, 4) + 4;
  if (S->Failed || Hlit > 286 || Hdist > 30) {
    return FALSE;
  }
  SetMem (ClLens, sizeof (ClLens), 0);
  for (Index = 0; Index < Hclen; Index++) {
    ClLens[mClOrder[Index]] = (UINT8)BhNeed (S, 3);
  }
  if (S->Failed || !BhBuild (ClTable, 7, ClLens, 19)) {
    return FALSE;
  }
  Total = Hlit + Hdist;
  for (Index = 0; Index < Total; ) {
    INT32   Sym = BhDecode (S, ClTable, 7);
    UINT32  Repeat;
    UINT8   Value;

    if (Sym < 0) {
      return FALSE;
    }
    if (Sym < 16) {
      S->Lengths[Index++] = (UINT8)Sym;
      continue;
    } else if (Sym == 16) {
      if (Index == 0) {
        return FALSE;
      }
      Repeat = 3 + BhNeed (S, 2);
      Value = S->Lengths[Index - 1];
    } else if (Sym == 17) {
      Repeat = 3 + BhNeed (S, 3);
      Value = 0;
    } else {
      Repeat = 11 + BhNeed (S, 7);
      Value = 0;
    }
    if (S->Failed || Index + Repeat > Total) {
      return FALSE;
    }
    while (Repeat-- != 0) {
      S->Lengths[Index++] = Value;
    }
  }
  if (S->Lengths[256] == 0) {
    return FALSE;      /* no end-of-block code */
  }
  if (!BhBuild (S->Lit, BH_BITS_MAX, S->Lengths, Hlit) ||
      !BhBuild (S->Dist, BH_BITS_MAX, &S->Lengths[Hlit], Hdist)) {
    return FALSE;
  }
  return BhBlockCodes (S);
}

STATIC
BOOLEAN
BhBlocks (
  IN OUT BH_INFL  *S
  )
{
  UINT32  Final;

  do {
    UINT32  Type;

    Final = BhNeed (S, 1);
    Type = BhNeed (S, 2);
    if (S->Failed) {
      return FALSE;
    }
    switch (Type) {
    case 0:
      if (!BhBlockStored (S)) {
        return FALSE;
      }
      break;
    case 1:
      if (!BhBuildFixed (S) || !BhBlockCodes (S)) {
        return FALSE;
      }
      break;
    case 2:
      if (!BhBlockDynamic (S)) {
        return FALSE;
      }
      break;
    default:
      return FALSE;
    }
  } while (Final == 0);
  return TRUE;
}

/* ---- entry points ---- */

STATIC
BOOLEAN
BhRun (
  IN OUT BH_INFL  *S,
  IN UINTN        Start,
  OUT UINTN       *End,
  OUT UINT64      *OutSize
  )
{
  BOOLEAN  Ok;

  S->InPos = Start;
  S->Start = Start;
  Ok = BhBlocks (S);
  if (Ok) {
    *End = Start + (UINTN)(((S->BitTotal - S->BitCnt) + 7) / 8);
    if (S->WinLen != 0) {
      Ok = S->Out (S->Ctx, S->Win, S->WinLen);
    }
    *OutSize = S->OutTotal;
  }
  return Ok;
}

BOOLEAN
BhInflateRaw (
  IN CONST UINT8          *In,
  IN UINTN                InSize,
  IN UINTN                Start,
  OUT UINTN               *End,
  IN BH_INFLATE_OUT_FN    Out,
  IN VOID                 *Ctx,
  OUT UINT64              *OutSize
  )
{
  BH_INFL  *S;
  BOOLEAN  Ok;

  if (Start > InSize) {
    return FALSE;
  }
  S = AllocateZeroPool (sizeof (*S));
  if (S == NULL) {
    return FALSE;
  }
  S->Lit = AllocatePool ((UINTN)sizeof (UINT16) << BH_BITS_MAX);
  S->Dist = AllocatePool ((UINTN)sizeof (UINT16) << BH_BITS_MAX);
  Ok = (BOOLEAN)(S->Lit != NULL && S->Dist != NULL);
  if (Ok) {
    S->In = In;
    S->InSize = InSize;
    S->Out = Out;
    S->Ctx = Ctx;
    Ok = BhRun (S, Start, End, OutSize);
  }
  if (S->Lit != NULL) {
    FreePool (S->Lit);
  }
  if (S->Dist != NULL) {
    FreePool (S->Dist);
  }
  FreePool (S);
  return Ok;
}

BOOLEAN
BhGzipDecode (
  IN CONST UINT8          *In,
  IN UINTN                InSize,
  OUT UINTN               *Consumed,
  IN BH_INFLATE_OUT_FN    Out,
  IN VOID                 *Ctx,
  OUT UINT64              *OutSize
  )
{
  UINTN   Pos = 10;
  UINT32  Flags;
  UINTN   End;
  BOOLEAN Ok;

  if (InSize < 18 || In[0] != 0x1F || In[1] != 0x8B || In[2] != 8) {
    return FALSE;
  }
  Flags = In[3];
  if ((Flags & 0x04) != 0) {
    UINTN  Xlen = (UINTN)In[10] | ((UINTN)In[11] << 8);

    Pos += 2 + Xlen;
  }
  if ((Flags & 0x08) != 0) {
    while (Pos < InSize && In[Pos] != 0) {
      Pos++;
    }
    Pos++;
  }
  if ((Flags & 0x10) != 0) {
    while (Pos < InSize && In[Pos] != 0) {
      Pos++;
    }
    Pos++;
  }
  if ((Flags & 0x02) != 0) {
    Pos += 2;
  }
  if (Pos + 8 > InSize) {
    return FALSE;
  }
  Ok = BhInflateRaw (In, InSize, Pos, &End, Out, Ctx, OutSize);
  if (!Ok) {
    return FALSE;
  }
  /* CRC32, then ISIZE: the uncompressed size modulo 2^32. */
  if (End + 8 > InSize || BhLe32 (&In[End + 4]) != (UINT32)*OutSize) {
    return FALSE;
  }
  *Consumed = End + 8;
  return TRUE;
}
