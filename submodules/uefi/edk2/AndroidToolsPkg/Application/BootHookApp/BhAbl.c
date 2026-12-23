/** @file
 *  Extracts LinuxLoader.efi from an ABL image for BootHookApp.
 *
 *  The image is an ELF wrapper whose loadable segment is a firmware volume
 *  (at 0x1000 on everything current). The volume holds one file of type
 *  FIRMWARE_VOLUME_IMAGE whose only section is an LZMA compressed guided
 *  section; decompressed, that is a section stream carrying the inner volume
 *  with the application. This walker does not rely on those exact offsets: it
 *  finds every volume by its "_FVH" signature and descends through whatever
 *  files, sections and nested volumes it meets, decoding guided sections on
 *  the way, until a PE32 section turns up.
 *
 *  The LZMA decoder is MdeModulePkg's, through LzmaDecompressLib rather than
 *  ExtractGuidedSectionLib: that library sizes its handler table from a PCD,
 *  and this package has no PCD database.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiLib.h>
#include <Pi/PiFirmwareFile.h>
#include <Pi/PiFirmwareVolume.h>
#include <Guid/LzmaDecompress.h>

#include "BhAbl.h"

#define BH_WALK_DEPTH    4
#define BH_DECODED_MAX   (64 * 1024 * 1024)

/* MdeModulePkg/Library/LzmaCustomDecompressLib/LzmaDecompress.c */
RETURN_STATUS
LzmaUefiDecompressGetInfo (
  IN CONST VOID   *Source,
  IN UINT32       SourceSize,
  OUT UINT32      *DestinationSize,
  OUT UINT32      *ScratchSize
  );

RETURN_STATUS
LzmaUefiDecompress (
  IN CONST VOID   *Source,
  IN UINT32       SourceSize,
  IN OUT VOID     *Destination,
  IN OUT VOID     *Scratch
  );

#define LZMA_SCRATCH_SIZE  SIZE_64KB

STATIC
BOOLEAN
BhWalkSections (
  IN CONST UINT8      *Data,
  IN UINTN            Size,
  IN UINTN            Depth,
  IN OUT BH_ABL_IMAGE *Result
  );

STATIC
BOOLEAN
BhWalkFv (
  IN CONST UINT8      *Fv,
  IN UINTN            Size,
  IN UINTN            Depth,
  IN OUT BH_ABL_IMAGE *Result
  );

/* ---- headers ---- */

STATIC
UINT32
BhSectionSize (
  IN CONST EFI_COMMON_SECTION_HEADER  *Section
  )
{
  return (UINT32)Section->Size[0] | ((UINT32)Section->Size[1] << 8) |
         ((UINT32)Section->Size[2] << 16);
}

/* 4 for a common header, 8 for the extended one. */
STATIC
UINTN
BhSectionHeaderSize (
  IN CONST EFI_COMMON_SECTION_HEADER  *Section
  )
{
  if (BhSectionSize (Section) == 0xFFFFFF) {
    return sizeof (EFI_COMMON_SECTION_HEADER2);
  }
  return sizeof (*Section);
}

STATIC
UINT32
BhFileTotalSize (
  IN CONST EFI_FFS_FILE_HEADER  *File,
  OUT UINTN                     *HeaderSize
  )
{
  if ((File->Attributes & FFS_ATTRIB_LARGE_FILE) != 0) {
    *HeaderSize = sizeof (EFI_FFS_FILE_HEADER2);
    return (UINT32)((CONST EFI_FFS_FILE_HEADER2 *)File)->ExtendedSize;
  }
  *HeaderSize = sizeof (*File);
  return (UINT32)File->Size[0] | ((UINT32)File->Size[1] << 8) |
         ((UINT32)File->Size[2] << 16);
}

/* ---- sections ---- */

/* What kept the last section from being walked. Kept, not said: a volume may
 * well hold sections this walker cannot open and still the application. It is
 * reported only when the whole image turns out to hold none. */
STATIC CONST CHAR8  *mClosedReason;

/* A guided section that needs processing: decode it and walk what comes out. */
STATIC
BOOLEAN
BhDecodeGuided (
  IN CONST EFI_COMMON_SECTION_HEADER  *Section,
  IN UINTN                            SectionSize,
  IN UINTN                            Depth,
  IN OUT BH_ABL_IMAGE                 *Result
  )
{
  CONST EFI_GUID  *Guid;
  UINT16          DataOffset;
  UINT16          Attributes;
  UINT32          DecodedSize = 0;
  UINT32          ScratchSize = 0;
  VOID           *Decoded;
  VOID           *Scratch;
  BOOLEAN         Found;
  BOOLEAN         Ok;

  if (BhSectionSize (Section) == 0xFFFFFF) {
    CONST EFI_GUID_DEFINED_SECTION2  *Extended =
      (CONST EFI_GUID_DEFINED_SECTION2 *)Section;

    Guid       = &Extended->SectionDefinitionGuid;
    DataOffset = Extended->DataOffset;
    Attributes = Extended->Attributes;
  } else {
    CONST EFI_GUID_DEFINED_SECTION  *Common =
      (CONST EFI_GUID_DEFINED_SECTION *)Section;

    Guid       = &Common->SectionDefinitionGuid;
    DataOffset = Common->DataOffset;
    Attributes = Common->Attributes;
  }
  if (DataOffset >= SectionSize) {
    mClosedReason = "a malformed guided section";
    return FALSE;
  }
  if ((Attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED) == 0) {
    return BhWalkSections (&((CONST UINT8 *)Section)[DataOffset], SectionSize - DataOffset,
                           Depth + 1, Result);
  }
  if (!CompareGuid (Guid, &gLzmaCustomDecompressGuid)) {
    mClosedReason = "a guided section with an unknown GUID";
    return FALSE;
  }
  if (LzmaUefiDecompressGetInfo (
        &((CONST UINT8 *)Section)[DataOffset],
        (UINT32)(SectionSize - DataOffset),
        &DecodedSize,
        &ScratchSize
        ) != RETURN_SUCCESS ||
      DecodedSize == 0 || DecodedSize > BH_DECODED_MAX)
  {
    mClosedReason = "an LZMA section that did not decode";
    return FALSE;
  }
  Decoded = AllocatePool (DecodedSize);
  Scratch = AllocatePool (LZMA_SCRATCH_SIZE);
  Ok = (BOOLEAN)(Decoded != NULL && Scratch != NULL &&
                 ScratchSize <= LZMA_SCRATCH_SIZE &&
                 LzmaUefiDecompress (
                   &((CONST UINT8 *)Section)[DataOffset],
                   (UINT32)(SectionSize - DataOffset),
                   Decoded,
                   Scratch
                   ) == RETURN_SUCCESS);
  if (!Ok) {
    mClosedReason = "an LZMA section that did not decode";
  }
  Found = (BOOLEAN)(Ok && BhWalkSections (Decoded, DecodedSize, Depth + 1, Result));
  if (Found && (UINT8 *)Result->Pe >= (UINT8 *)Decoded &&
      (UINT8 *)Result->Pe < (UINT8 *)Decoded + DecodedSize)
  {
    Result->Owner = Decoded;    /* keep it until LoadImage() has copied the image */
  } else if (Decoded != NULL) {
    FreePool (Decoded);
  }
  if (Scratch != NULL) {
    FreePool (Scratch);
  }
  return Found;
}

/* ---- walkers ---- */

STATIC
BOOLEAN
BhWalkSections (
  IN CONST UINT8     *Data,
  IN UINTN           Size,
  IN UINTN           Depth,
  IN OUT BH_ABL_IMAGE *Result
  )
{
  UINTN  Offset = 0;

  while (Size >= Offset && Size - Offset >= sizeof (EFI_COMMON_SECTION_HEADER)) {
    CONST EFI_COMMON_SECTION_HEADER  *Section =
      (CONST EFI_COMMON_SECTION_HEADER *)&Data[Offset];
    UINTN                            HeaderSize = BhSectionHeaderSize (Section);
    UINTN                            SectionSize = BhSectionSize (Section);

    if (BhSectionSize (Section) == 0xFFFFFF) {
      SectionSize =
        ((CONST EFI_COMMON_SECTION_HEADER2 *)Section)->ExtendedSize;
    }
    if (SectionSize < HeaderSize || SectionSize > Size - Offset) {
      break;
    }
    switch (Section->Type) {
    case EFI_SECTION_PE32:
      Result->Pe       = (UINT8 *)Section + HeaderSize;
      Result->PeSize   = SectionSize - HeaderSize;
      Result->Owner    = NULL;
      return TRUE;

    case EFI_SECTION_GUID_DEFINED:
      if (BhDecodeGuided (Section, SectionSize, Depth, Result)) {
        return TRUE;
      }
      break;

    case EFI_SECTION_FIRMWARE_VOLUME_IMAGE:
      if (Depth < BH_WALK_DEPTH &&
          BhWalkFv (&Data[Offset + HeaderSize], SectionSize - HeaderSize, Depth + 1, Result))
      {
        return TRUE;
      }
      break;

    default:
      break;
    }
    Offset += ALIGN_VALUE (SectionSize, 4);
  }
  return FALSE;
}

STATIC
BOOLEAN
BhWalkFv (
  IN CONST UINT8     *Fv,
  IN UINTN           Size,
  IN UINTN           Depth,
  IN OUT BH_ABL_IMAGE *Result
  )
{
  CONST EFI_FIRMWARE_VOLUME_HEADER  *Header = (CONST EFI_FIRMWARE_VOLUME_HEADER *)Fv;
  UINTN                             Offset;
  UINTN                             FvLength;

  if (Size < sizeof (*Header) || Header->HeaderLength < sizeof (*Header)) {
    return FALSE;
  }
  FvLength = (UINTN)Header->FvLength;
  if (FvLength < Header->HeaderLength || FvLength > Size) {
    return FALSE;
  }
  Offset = ALIGN_VALUE (Header->HeaderLength, 8);
  while (Offset + sizeof (EFI_FFS_FILE_HEADER) <= FvLength) {
    CONST EFI_FFS_FILE_HEADER  *File = (CONST EFI_FFS_FILE_HEADER *)&Fv[Offset];
    UINTN                      HeaderSize;
    UINT32                     FileSize = BhFileTotalSize (File, &HeaderSize);
    UINT8                      State;

    if (FileSize < HeaderSize || FileSize > FvLength - Offset) {
      break;
    }
    /* Bits are inverted in volumes whose flash erases to ones. */
    State = File->State;
    if ((Header->Attributes & EFI_FVB2_ERASE_POLARITY) != 0) {
      State = (UINT8)~State;
    }
    if (File->Type != EFI_FV_FILETYPE_FFS_PAD &&
        (State & EFI_FILE_DELETED) == 0 &&
        Depth < BH_WALK_DEPTH &&
        BhWalkSections (&Fv[Offset + HeaderSize], FileSize - HeaderSize, Depth, Result))
    {
      return TRUE;
    }
    Offset = ALIGN_VALUE (Offset + FileSize, 8);
  }
  return FALSE;
}

/* ---- public interface ---- */

BOOLEAN
BhAblExtract (
  IN CONST UINT8      *Image,
  IN UINTN            ImageSize,
  OUT BH_ABL_IMAGE    *Result
  )
{
  UINTN  Offset;

  Result->Pe     = NULL;
  Result->PeSize = 0;
  Result->Owner  = NULL;
  /* Volumes start 8-byte aligned and carry "_FVH" 40 bytes in. */
  for (Offset = 40; Offset + sizeof (EFI_FIRMWARE_VOLUME_HEADER) <= ImageSize; Offset += 8) {
    if (ReadUnaligned32 ((CONST UINT32 *)&Image[Offset]) != EFI_FVH_SIGNATURE) {
      continue;
    }
    if (BhWalkFv (&Image[Offset - 40], ImageSize - (Offset - 40), 0, Result)) {
      return TRUE;
    }
  }
  if (mClosedReason != NULL) {
    Print (L"BootHook: no application found in the ABL image, %a\n", mClosedReason);
  } else {
    Print (L"BootHook: no application found in the ABL image\n");
  }
  return FALSE;
}
