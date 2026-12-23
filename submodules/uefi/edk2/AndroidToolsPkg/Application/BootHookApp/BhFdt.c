/** @file
 *  Finds and edits the device tree the ABL hands to Linux, for BootHookApp.
 *
 *  Nothing in the firmware points at that tree: it is a plain buffer inside
 *  the boot memory region the ABL allocated (kept in the KernelBaseAddr and
 *  KernelSize variables), filled by UpdateDeviceTree() right before
 *  ExitBootServices(). So the region is walked page by page for a device tree
 *  whose /chosen names an initrd in RAM, preferring the one that sits at the
 *  ABL's fixed distance in front of that initrd. Without the variables, every
 *  RAM region the firmware maps is walked the same way.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <libfdt.h>

#include "BhFdt.h"

#define BH_REGION_MAX   (1024ULL * 1024 * 1024)
#define BH_INITRD_MAX   (1024ULL * 1024 * 1024)
/* DT_SIZE_2MB + one page: how far in front of the initrd the ABL loads the tree */
#define BH_DT_DISTANCE     (2 * 1024 * 1024 + EFI_PAGE_SIZE)
#define BH_NEXT_DESCRIPTOR(Ptr, Size) \
  ((EFI_MEMORY_DESCRIPTOR *)((UINT8 *)(Ptr) + (Size)))

/* ---- memory map ---- */

STATIC
BOOLEAN
BhMemoryMap (
  OUT EFI_MEMORY_DESCRIPTOR  **Map,
  OUT UINTN                  *Count,
  OUT UINTN                  *DescriptorSize
  )
{
  EFI_MEMORY_DESCRIPTOR  *Descriptors;
  UINTN                  Size = 0;
  UINT32                 Version;
  EFI_STATUS             Status;

  *Map = NULL;
  Status = gBS->GetMemoryMap (&Size, NULL, NULL, DescriptorSize, &Version);
  if (Status != EFI_BUFFER_TOO_SMALL) {
    return FALSE;
  }
  /* The map grows while we allocate; leave room for a few more entries. */
  Size += 4 * *DescriptorSize;
  Descriptors = AllocatePool (Size);
  if (Descriptors == NULL) {
    return FALSE;
  }
  Status = gBS->GetMemoryMap (&Size, Descriptors, NULL, DescriptorSize, &Version);
  if (EFI_ERROR (Status)) {
    FreePool (Descriptors);
    return FALSE;
  }
  *Map   = Descriptors;
  *Count = Size / *DescriptorSize;
  return TRUE;
}

/* TRUE when the whole of [Addr, Addr + Size) lies in memory the firmware
 * treats as RAM, i.e. memory that may safely be read. */
STATIC
BOOLEAN
BhIsRam (
  IN UINT64  Addr,
  IN UINT64  Size
  )
{
  EFI_MEMORY_DESCRIPTOR  *Map;
  EFI_MEMORY_DESCRIPTOR  *Descriptor;
  UINTN                  Count;
  UINTN                  DescriptorSize;
  UINTN                  Index;
  BOOLEAN                Found = FALSE;

  if (!BhMemoryMap (&Map, &Count, &DescriptorSize)) {
    return FALSE;
  }
  for (Index = 0, Descriptor = Map; Index < Count && !Found;
       Index++, Descriptor = BH_NEXT_DESCRIPTOR (Descriptor, DescriptorSize))
  {
    if (Descriptor->Type < EfiLoaderCode || Descriptor->Type > EfiConventionalMemory) {
      continue;
    }
    Found = (BOOLEAN)(Addr >= Descriptor->PhysicalStart &&
                      Addr + Size <= Descriptor->PhysicalStart +
                                   EFI_PAGES_TO_SIZE (Descriptor->NumberOfPages));
  }
  FreePool (Map);
  return Found;
}

/* ---- finding the tree ---- */

/* The initrd /chosen of this tree names, if there is one and it lies in RAM. */
STATIC
BOOLEAN
BhChosenInitrd (
  IN VOID               *Fdt,
  OUT BH_INITRD_RANGE   *Range
  )
{
  CONST fdt64_t  *Value;
  INT32          Node;
  INT32          Length;

  Node = fdt_path_offset (Fdt, "/chosen");
  if (Node < 0) {
    return FALSE;
  }
  Value = fdt_getprop (Fdt, Node, "linux,initrd-start", &Length);
  if (Value == NULL || Length != (INT32)sizeof (*Value)) {
    return FALSE;
  }
  Range->Start = fdt64_to_cpu (*Value);
  Value = fdt_getprop (Fdt, Node, "linux,initrd-end", &Length);
  if (Value == NULL || Length != (INT32)sizeof (*Value)) {
    return FALSE;
  }
  Range->End = fdt64_to_cpu (*Value);
  if (Range->Start >= Range->End || Range->End - Range->Start > BH_INITRD_MAX) {
    return FALSE;
  }
  return BhIsRam (Range->Start, Range->End - Range->Start);
}

/* Walks [Base, Base + Size) for device trees. Returns the tree at the ABL's
 * distance in front of its initrd, or else the first one seen. */
STATIC
VOID *
BhScanRegion (
  IN UINT64             Base,
  IN UINT64             Size,
  OUT BH_INITRD_RANGE   *Range
  )
{
  UINT64           Address;
  UINT64           Limit = Base + Size;
  VOID            *Fallback = NULL;
  BH_INITRD_RANGE  FallbackRange;

  for (Address = ALIGN_VALUE (Base, EFI_PAGE_SIZE);
       Address + EFI_PAGE_SIZE <= Limit; Address += EFI_PAGE_SIZE) {
    VOID            *Fdt = (VOID *)(UINTN)Address;
    BH_INITRD_RANGE  Found;

    if (fdt_magic (Fdt) != FDT_MAGIC || fdt_check_header (Fdt) != 0) {
      continue;
    }
    if ((UINT64)fdt_totalsize (Fdt) > Limit - Address) {
      continue;
    }
    if (!BhChosenInitrd (Fdt, &Found)) {
      continue;
    }
    if (Found.Start == Address + BH_DT_DISTANCE) {
      *Range = Found;
      return Fdt;
    }
    if (Fallback == NULL) {
      Fallback      = Fdt;
      FallbackRange = Found;
    }
  }
  if (Fallback != NULL) {
    *Range = FallbackRange;
  }
  return Fallback;
}

/* The region SetandGetLoadAddr() reserved for kernel, tree and initrd. */
STATIC
BOOLEAN
BhBootRegion (
  OUT UINT64  *Base,
  OUT UINT64  *Size
  )
{
  UINTN  Length;

  Length = sizeof (*Base);
  if (gRT->GetVariable (L"KernelBaseAddr", &gQcomTokenSpaceGuid, NULL, &Length, Base) !=
          EFI_SUCCESS || Length != sizeof (*Base))
  {
    return FALSE;
  }
  Length = sizeof (*Size);
  if (gRT->GetVariable (L"KernelSize", &gQcomTokenSpaceGuid, NULL, &Length, Size) !=
          EFI_SUCCESS || Length != sizeof (*Size))
  {
    return FALSE;
  }
  return (BOOLEAN)(*Base != 0 && *Size != 0 && *Size <= BH_REGION_MAX &&
                   *Base + *Size > *Base);
}

STATIC
VOID *
BhScanRam (
  OUT BH_INITRD_RANGE  *Range
  )
{
  EFI_MEMORY_DESCRIPTOR  *Map;
  EFI_MEMORY_DESCRIPTOR  *Descriptor;
  UINTN                  Count;
  UINTN                  DescriptorSize;
  UINTN                  Index;
  VOID                  *Fallback = NULL;
  BH_INITRD_RANGE        FallbackRange;

  if (!BhMemoryMap (&Map, &Count, &DescriptorSize)) {
    return NULL;
  }
  for (Index = 0, Descriptor = Map; Index < Count;
       Index++, Descriptor = BH_NEXT_DESCRIPTOR (Descriptor, DescriptorSize))
  {
    UINT64            Base = Descriptor->PhysicalStart;
    UINT64            Size = EFI_PAGES_TO_SIZE (Descriptor->NumberOfPages);
    VOID             *Fdt;
    BH_INITRD_RANGE   Found;

    if (Descriptor->Type < EfiLoaderCode || Descriptor->Type > EfiConventionalMemory ||
        Size < EFI_PAGE_SIZE)
    {
      continue;
    }
    Fdt = BhScanRegion (Base, Size, &Found);
    if (Fdt == NULL) {
      continue;
    }
    if (Found.Start == (UINT64)(UINTN)Fdt + BH_DT_DISTANCE) {
      *Range = Found;
      FreePool (Map);
      return Fdt;
    }
    if (Fallback == NULL) {
      Fallback      = Fdt;
      FallbackRange = Found;
    }
  }
  FreePool (Map);
  if (Fallback != NULL) {
    *Range = FallbackRange;
  }
  return Fallback;
}

/* ---- public interface ---- */

VOID *
BhFdtLocate (
  OUT BH_INITRD_RANGE  *Range
  )
{
  UINT64  Base;
  UINT64  Size;
  VOID   *Fdt;

  if (BhBootRegion (&Base, &Size)) {
    Fdt = BhScanRegion (Base, Size, Range);
    if (Fdt != NULL) {
      return Fdt;
    }
  }
  Fdt = BhScanRam (Range);
  if (Fdt == NULL) {
    Print (L"BootHook: no device tree with an initrd in memory\n");
  }
  return Fdt;
}

BOOLEAN
BhFdtSetInitrd (
  IN VOID    *Fdt,
  IN UINT64  Start,
  IN UINT64  End
  )
{
  UINTN    OldSize = fdt_totalsize (Fdt);
  VOID    *Work;
  INT32    Node;
  BOOLEAN  Done = FALSE;

  Work = AllocatePool (OldSize + EFI_PAGE_SIZE);
  if (Work == NULL) {
    return FALSE;
  }
  /* Work on a copy opened for writing, then put the packed result back. */
  if (fdt_open_into (Fdt, Work, (INT32)(OldSize + EFI_PAGE_SIZE)) == 0) {
    Node = fdt_path_offset (Work, "/chosen");
    if (Node >= 0 &&
        fdt_setprop_u64 (Work, Node, "linux,initrd-start", Start) == 0 &&
        fdt_setprop_u64 (Work, Node, "linux,initrd-end", End) == 0 &&
        fdt_pack (Work) == 0)
    {
      UINTN  NewSize = fdt_totalsize (Work);

      if (NewSize <= OldSize) {
        CopyMem (Fdt, Work, NewSize);
        Done = TRUE;
      }
    }
  }
  FreePool (Work);
  return Done;
}
