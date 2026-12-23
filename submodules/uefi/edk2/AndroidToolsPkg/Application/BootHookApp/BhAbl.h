/** @file
 *  Extracts LinuxLoader.efi from an ABL image.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef __BH_ABL_H__
#define __BH_ABL_H__

#include <Uefi.h>

typedef struct {
  UINT8   *Pe;        /* the PE image, inside the ABL buffer or inside Owner */
  UINTN    PeSize;
  VOID    *Owner;     /* buffer to FreePool() once LoadImage() has copied the
                       * image, NULL when Pe lies inside the ABL buffer */
} BH_ABL_IMAGE;

/* Walks the firmware volume inside an ABL image until it finds the application.
 * Nothing is assumed about offsets: the volume is found by its "_FVH"
 *  signature and followed through the file and section headers, decoding the
 *  LZMA compressed sections on the way. */
BOOLEAN
BhAblExtract (
  IN CONST UINT8      *Image,
  IN UINTN            ImageSize,
  OUT BH_ABL_IMAGE    *Result
  );

#endif /* __BH_ABL_H__ */
