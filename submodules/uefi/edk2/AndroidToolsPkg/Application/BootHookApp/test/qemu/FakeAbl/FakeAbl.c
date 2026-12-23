/** @file
 *  FakeAbl - stands in for the stock ABL where BootHookApp is tested under
 *  QEMU (qemu-system-aarch64, virt machine, EDK2 firmware).
 *
 *  It does what QcomModulePkg's BootLinux() does, in the same order and at
 *  the same addresses, so that BootHookApp sees what it sees on a phone:
 *   - a boot memory region, announced in the KernelBaseAddr and KernelSize
 *     variables (SetandGetLoadAddr());
 *   - the kernel at its base;
 *   - the ramdisks back to back at the bottom of the kernel reservation,
 *     followed by the bootconfig with its size, checksum and trailer
 *     (LoadAddrAndDTUpdate(), AddBootconfigParameters());
 *   - the device tree 2 MiB + one page in front of them, /chosen filled in
 *     with bootargs and linux,initrd-start/end and packed (UpdateDeviceTree());
 *   - ShutdownUefiBootServices(), PreparePlatformHardware() and the jump.
 *
 *  The inputs are read from \EFI\BOOT on the first file system that has an
 *  Image there: Image, cmdline.txt, vendor_ramdisk.bin, boot_ramdisk.bin and
 *  bootconfig.txt and, where the real ABL takes it from vendor_boot, the
 *  device tree as dtb. The test scripts in this directory produce them. The
 *  firmware's tree from the configuration table, or QEMU's own handed in with
 *  -dtb, serve when there is no such file.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#include <Uefi.h>
#include <Library/ArmLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiApplicationEntryPoint.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/SimpleFileSystem.h>
#include <Guid/FileInfo.h>
#include <Guid/Fdt.h>
#include <libfdt.h>

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a)  (sizeof (a) / sizeof ((a)[0]))
#endif

#define FA_INPUT_DIR     L"\\EFI\\BOOT"
/* RamdiskEndAddress on current boards: the kernel's reservation */
#define FA_KERNEL_RESERVED  (64ULL * 1024 * 1024)
/* MIN_KIMG_ALIGN: the kernel maps itself in 2 MiB blocks */
#define FA_KERNEL_ALIGN     (2ULL * 1024 * 1024)
#define FA_PAGE             EFI_PAGE_SIZE
#define FA_DT_SIZE          (2 * 1024 * 1024)
/* room behind the ramdisks for the bootconfig and what the ABL adds to it */
#define FA_BOOTCONFIG_ROOM  (64 * 1024)

typedef VOID (*LINUX_KERNEL) (UINT64, UINTN, UINTN, UINTN);

/* ---- inputs ---- */

/* QEMU's own device tree when the firmware keeps its out of the configuration
 * table: -dtb puts it on the loader file system AAVMF exposes as a volume. */
STATIC
VOID *
FaQemuDtb (
  OUT UINTN  *Size
  )
{
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *FileSystem;
  EFI_HANDLE                       *Handles;
  EFI_FILE                         *Root;
  EFI_FILE                         *Found = NULL;
  UINTN                            Count;
  UINTN                            Index;
  VOID                            *Dtb = NULL;
  UINT8                            Buffer[8];

  *Size = 0;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid,
                                          NULL, &Count, &Handles)))
  {
    return NULL;
  }
  for (Index = 0; Index < Count && Found == NULL; Index++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiSimpleFileSystemProtocolGuid,
                                        (VOID **)&FileSystem)) ||
        EFI_ERROR (FileSystem->OpenVolume (FileSystem, &Root)))
    {
      continue;
    }
    if (!EFI_ERROR (Root->Open (Root, &Found, L"\\dtb", EFI_FILE_MODE_READ, 0))) {
      Count = sizeof (Buffer);
      if (EFI_ERROR (Found->Read (Found, &Count, Buffer)) ||
          *(CONST UINT32 *)Buffer != SwapBytes32 (0xD00DFEED))
      {
        Found->Close (Found);
        Found = NULL;
      }
    }
    Root->Close (Root);
  }
  FreePool (Handles);
  if (Found == NULL) {
    return NULL;
  }
  Found->SetPosition (Found, 0);
  *Size = 0;
  Found->GetInfo (Found, &gEfiFileInfoGuid, Size, NULL);
  Dtb = AllocatePool (*Size);
  if (Dtb == NULL || EFI_ERROR (Found->Read (Found, Size, Dtb))) {
    FreePool (Dtb);
    Dtb = NULL;
  }
  Found->Close (Found);
  return Dtb;
}

STATIC
EFI_STATUS
FaOpenInputs (
  OUT EFI_FILE  **Directory
  )
{
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *FileSystem;
  EFI_HANDLE                       *Handles;
  EFI_FILE                         *Root;
  EFI_FILE                         *Probe;
  EFI_FILE                         *Found = NULL;
  UINTN                            Count;
  UINTN                            Index;
  EFI_STATUS                       Status;

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL,
                                    &Count, &Handles);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  for (Index = 0; Index < Count && Found == NULL; Index++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiSimpleFileSystemProtocolGuid,
                                        (VOID **)&FileSystem)) ||
        EFI_ERROR (FileSystem->OpenVolume (FileSystem, &Root)))
    {
      continue;
    }
    if (!EFI_ERROR (Root->Open (Root, &Probe, FA_INPUT_DIR L"\\Image",
                                EFI_FILE_MODE_READ, 0)))
    {
      Probe->Close (Probe);
      if (EFI_ERROR (Root->Open (Root, &Found, FA_INPUT_DIR, EFI_FILE_MODE_READ, 0))) {
        Found = NULL;
      }
    }
    Root->Close (Root);
  }
  FreePool (Handles);
  *Directory = Found;
  return (Found != NULL) ? EFI_SUCCESS : EFI_NOT_FOUND;
}

STATIC
EFI_STATUS
FaReadFile (
  IN EFI_FILE     *Directory,
  IN CONST CHAR16 *Name,
  OUT VOID       **Data,
  OUT UINTN       *Size
  )
{
  EFI_FILE      *File;
  EFI_FILE_INFO *Info;
  VOID          *Buffer;
  UINTN         FileSize;
  UINTN         Length;
  EFI_STATUS    Status;

  *Data = NULL;
  *Size = 0;
  Status = Directory->Open (Directory, &File, (CHAR16 *)Name, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Length = 0;
  File->GetInfo (File, &gEfiFileInfoGuid, &Length, NULL);
  Info = AllocatePool (Length);
  if (Info == NULL) {
    Status = EFI_OUT_OF_RESOURCES;
  } else {
    Status = File->GetInfo (File, &gEfiFileInfoGuid, &Length, Info);
    FileSize = (UINTN)Info->FileSize;
    FreePool (Info);
  }
  if (!EFI_ERROR (Status)) {
    Buffer = AllocatePool (FileSize > 0 ? FileSize : 1);
    if (Buffer == NULL) {
      Status = EFI_OUT_OF_RESOURCES;
    } else {
      Length = FileSize;
      Status = File->Read (File, &Length, Buffer);
      if (!EFI_ERROR (Status) && Length != FileSize) {
        Status = EFI_DEVICE_ERROR;
      }
      if (EFI_ERROR (Status)) {
        FreePool (Buffer);
      } else {
        *Data = Buffer;
        *Size = FileSize;
      }
    }
  }
  File->Close (File);
  return Status;
}

/* ---- bootconfig, as Bootconfig.c and AddBootconfigParameters() build it ---- */

/* Appends text to the bootconfig being written at *Cursor. */
STATIC
VOID
FaBootconfigText (
  IN OUT UINT8       **Cursor,
  IN CONST UINT8     *Text,
  IN UINTN           Size
  )
{
  UINTN  Index;

  for (Index = 0; Index < Size; Index++) {
    /* the kernel cmdline is blank separated, the bootconfig newline separated */
    (*Cursor)[Index] = (Text[Index] == ' ') ? '\n' : Text[Index];
  }
  *Cursor += Size;
}

/* [text][NUL padding to 4][size u32][checksum u32]["#BOOTCONFIG\n"] */
STATIC
UINTN
FaBootconfigFinish (
  IN OUT UINT8  *Start,
  IN OUT UINT8  *Cursor
  )
{
  UINT32  Size;
  UINT32  Checksum = 0;
  UINTN   Index;

  while ((UINTN)(Cursor - Start) & 3) {
    *Cursor++ = 0;
  }
  Size = (UINT32)(Cursor - Start);
  for (Index = 0; Index < Size; Index++) {
    Checksum += Start[Index];
  }
  *Cursor++ = (UINT8)Size;
  *Cursor++ = (UINT8)(Size >> 8);
  *Cursor++ = (UINT8)(Size >> 16);
  *Cursor++ = (UINT8)(Size >> 24);
  *Cursor++ = (UINT8)Checksum;
  *Cursor++ = (UINT8)(Checksum >> 8);
  *Cursor++ = (UINT8)(Checksum >> 16);
  *Cursor++ = (UINT8)(Checksum >> 24);
  CopyMem (Cursor, "#BOOTCONFIG\n", 12);
  Cursor += 12;
  return (UINTN)(Cursor - Start);
}

/* ---- leaving the firmware, as ShutdownServices.c does it ---- */

STATIC
EFI_STATUS
FaShutdownUefiBootServices (
  VOID
  )
{
  EFI_MEMORY_DESCRIPTOR  *MemoryMap = NULL;
  UINTN                  MemoryMapSize = 0;
  UINTN                  MapKey;
  UINTN                  DescriptorSize;
  UINT32                 DescriptorVersion;
  UINTN                  Pages;
  EFI_STATUS             Status;

  do {
    Status = gBS->GetMemoryMap (&MemoryMapSize, MemoryMap, &MapKey, &DescriptorSize,
                                &DescriptorVersion);
    if (Status == EFI_BUFFER_TOO_SMALL) {
      Pages     = EFI_SIZE_TO_PAGES (MemoryMapSize) + 1;
      MemoryMap = AllocatePages (Pages);
      if (MemoryMap == NULL) {
        return EFI_OUT_OF_RESOURCES;
      }
      Status = gBS->GetMemoryMap (&MemoryMapSize, MemoryMap, &MapKey, &DescriptorSize,
                                  &DescriptorVersion);
    }
    /* Don't do anything between the GetMemoryMap() and ExitBootServices() */
    if (!EFI_ERROR (Status)) {
      Status = gBS->ExitBootServices (gImageHandle, MapKey);
      if (EFI_ERROR (Status)) {
        FreePages (MemoryMap, Pages);
        MemoryMap     = NULL;
        MemoryMapSize = 0;
      }
    }
  } while (EFI_ERROR (Status));
  return Status;
}

STATIC
VOID
FaPreparePlatformHardware (
  VOID
  )
{
  ArmDisableBranchPrediction ();
  ArmDisableInterrupts ();
  ArmDisableAsynchronousAbort ();
  ArmCleanInvalidateDataCache ();
  ArmCleanDataCache ();
  ArmInvalidateInstructionCache ();
  ArmDisableDataCache ();
  ArmDisableInstructionCache ();
  ArmDisableMmu ();
  ArmInvalidateTlb ();
}

/* ---- entry point ---- */

EFI_STATUS
EFIAPI
FakeAblEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_FILE                *Inputs;
  UINT8                   *Kernel;
  UINT8                   *Vendor;
  UINT8                   *Boot;
  UINT8                   *CmdLine;
  UINT8                   *StaticConfig;
  VOID                    *OriginalDtb = NULL;
  VOID                    *DtbFile = NULL;
  VOID                    *Dtb;
  UINTN                   KernelSize;
  UINTN                   VendorSize;
  UINTN                   BootSize;
  UINTN                   CmdLineSize;
  UINTN                   StaticConfigSize;
  UINTN                   DtbFileSize;
  UINTN                   RamdiskSize;
  UINTN                   RegionSize;
  UINTN                   BootconfigSize;
  UINTN                   CmdLineEnd;
  UINTN                   CmdLineLength = 0;
  UINTN                   DynamicLength = 0;
  UINTN                   Position;
  UINTN                   Index;
  CHAR8                   CmdLineText[1024];
  CHAR8                   Dynamic[1024];
  UINT8                  *Cursor;
  EFI_PHYSICAL_ADDRESS    Base = 0;
  EFI_PHYSICAL_ADDRESS    KernelLoadAddr;
  EFI_PHYSICAL_ADDRESS    RamdiskLoadAddr;
  EFI_PHYSICAL_ADDRESS    DeviceTreeLoadAddr;
  INT32                   Node;
  EFI_STATUS              Status;

  Status = FaOpenInputs (&Inputs);
  if (EFI_ERROR (Status)) {
    Print (L"FakeAbl: no \\EFI\\BOOT\\Image on any file system: %r\n", Status);
    return Status;
  }
  Status = FaReadFile (Inputs, L"Image", (VOID **)&Kernel, &KernelSize);
  if (!EFI_ERROR (Status)) {
    Status = FaReadFile (Inputs, L"cmdline.txt", (VOID **)&CmdLine, &CmdLineSize);
  }
  if (!EFI_ERROR (Status)) {
    Status = FaReadFile (Inputs, L"vendor_ramdisk.bin", (VOID **)&Vendor, &VendorSize);
  }
  if (!EFI_ERROR (Status)) {
    Status = FaReadFile (Inputs, L"boot_ramdisk.bin", (VOID **)&Boot, &BootSize);
  }
  if (!EFI_ERROR (Status)) {
    Status = FaReadFile (Inputs, L"bootconfig.txt", (VOID **)&StaticConfig, &StaticConfigSize);
  }
  /* The device tree of the platform, where the real ABL takes the one from
   * vendor_boot; QEMU's, dumped with -machine virt,dumpdtb. */
  if (!EFI_ERROR (Status)) {
    Status = FaReadFile (Inputs, L"dtb", (VOID **)&DtbFile, &DtbFileSize);
  }
  Inputs->Close (Inputs);
  if (EFI_ERROR (Status)) {
    Print (L"FakeAbl: cannot read an input: %r\n", Status);
    return Status;
  }
  OriginalDtb = DtbFile;
  if (OriginalDtb == NULL) {
    for (Index = 0; Index < SystemTable->NumberOfTableEntries; Index++) {
      if (CompareGuid (&SystemTable->ConfigurationTable[Index].VendorGuid, &gFdtTableGuid)) {
        OriginalDtb = SystemTable->ConfigurationTable[Index].VendorTable;
      }
    }
  }
  if (OriginalDtb == NULL) {
    UINTN  DtbSize;

    OriginalDtb = FaQemuDtb (&DtbSize);
  }
  if (OriginalDtb == NULL || KernelSize == 0 || KernelSize > FA_KERNEL_RESERVED) {
    Print (L"FakeAbl: no device tree from the firmware, or kernel of %x bytes\n", KernelSize);
    FreePool (Kernel);
    FreePool (Vendor);
    FreePool (Boot);
    FreePool (CmdLine);
    FreePool (StaticConfig);
    return EFI_INVALID_PARAMETER;
  }

  /* SetandGetLoadAddr(): one region for kernel, tree and ramdisks, the kernel
   * where the kernel wants to be: on a 2 MiB boundary. */
  RamdiskSize = VendorSize + BootSize;
  RegionSize  = FA_KERNEL_RESERVED + FA_DT_SIZE + FA_PAGE +
                EFI_SIZE_TO_PAGES (RamdiskSize + FA_BOOTCONFIG_ROOM) * EFI_PAGE_SIZE;
  Status = gBS->AllocatePages (AllocateAnyPages, EfiBootServicesData,
                               EFI_SIZE_TO_PAGES (RegionSize) + 512, &Base);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Base = ALIGN_VALUE (Base, FA_KERNEL_ALIGN);
  SetMem ((VOID *)(UINTN)Base, RegionSize, 0);
  /* The formulas of BootLinux.c, 412-421. */
  KernelLoadAddr    = Base;
  RamdiskLoadAddr   = Base + FA_KERNEL_RESERVED -
                      (ALIGN_VALUE (RamdiskSize, EFI_PAGE_SIZE) + EFI_PAGE_SIZE);
  DeviceTreeLoadAddr = RamdiskLoadAddr - (FA_DT_SIZE + EFI_PAGE_SIZE);
  gRT->SetVariable (L"KernelBaseAddr", &gQcomTokenSpaceGuid,
                    EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                    sizeof (Base), &Base);
  gRT->SetVariable (L"KernelSize", &gQcomTokenSpaceGuid,
                    EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                    sizeof (RegionSize), &RegionSize);
  Print (L"FakeAbl: boot region %lx-%lx, kernel %x bytes at %lx\n", Base, Base + RegionSize,
         KernelSize, KernelLoadAddr);

  /* LoadAddrAndDTUpdate(): kernel, then vendor ramdisk, then boot ramdisk. */
  CopyMem ((VOID *)(UINTN)KernelLoadAddr, Kernel, KernelSize);
  CopyMem ((VOID *)(UINTN)RamdiskLoadAddr, Vendor, VendorSize);
  CopyMem ((VOID *)(UINTN)(RamdiskLoadAddr + VendorSize), Boot, BootSize);
  Cursor = (UINT8 *)(UINTN)(RamdiskLoadAddr + VendorSize + BootSize);

  /* The static bootconfig from vendor_boot, then what the ABL makes of the
   * cmdline; each ends with a newline of its own. */
  while (StaticConfigSize > 0 &&
         (StaticConfig[StaticConfigSize - 1] == '\n' || StaticConfig[StaticConfigSize - 1] == 0))
  {
    StaticConfigSize--;
  }
  for (Position = 0; Position < CmdLineSize && CmdLine[Position] != 0; Position++) {
    ;
  }
  if (Position > sizeof (CmdLineText) - 1) {
    Position = sizeof (CmdLineText) - 1;
  }
  CmdLineEnd     = Position;
  Position       = 0;
  CmdLineLength  = 0;
  CmdLineText[0] = '\0';
  Dynamic[0]     = '\0';
  /* UpdateCmdLine(): the androidboot.* parameters leave the cmdline for the
   * bootconfig, one per line; the rest stays as it is. */
  for (Position = 0; Position < CmdLineEnd;) {
    UINTN  End = Position;

    while (End < CmdLineEnd && CmdLine[End] != ' ') {
      End++;
    }
    if (End > Position) {
      CHAR8  *Target;
      UINTN  *TargetLength;
      UINTN  Capacity;

      if (End - Position > sizeof ("androidboot.") - 1 &&
          CompareMem (&CmdLine[Position], "androidboot.", sizeof ("androidboot.") - 1) == 0)
      {
        Target        = Dynamic;
        TargetLength  = &DynamicLength;
        Capacity      = sizeof (Dynamic);
      } else {
        Target        = CmdLineText;
        TargetLength  = &CmdLineLength;
        Capacity      = sizeof (CmdLineText);
        if (*TargetLength != 0 && *TargetLength < Capacity) {
          Target[(*TargetLength)++] = ' ';
        }
      }
      for (Index = 0; Index < End - Position && *TargetLength + 2 < Capacity; Index++) {
        Target[(*TargetLength)++] = (CHAR8)CmdLine[Position + Index];
      }
      Target[*TargetLength] = '\0';
      if (Target == Dynamic && *TargetLength < Capacity) {
        Target[(*TargetLength)++] = '\n';
      }
    }
    Position = End + 1;
  }
  CmdLineText[CmdLineLength] = '\0';
  FaBootconfigText (&Cursor, StaticConfig, StaticConfigSize);
  CopyMem (Cursor, "\n", 1);
  Cursor += 1;
  FaBootconfigText (&Cursor, (UINT8 *)Dynamic, DynamicLength);
  BootconfigSize = FaBootconfigFinish ((UINT8 *)(UINTN)(RamdiskLoadAddr + RamdiskSize), Cursor);
  Print (L"FakeAbl: ramdisk %x bytes at %lx (vendor %x, boot %x), bootconfig %x bytes\n",
         RamdiskSize, RamdiskLoadAddr, VendorSize, BootSize, BootconfigSize);
  Print (L"FakeAbl: bootargs \"%a\"\n", CmdLineText);

  /* UpdateDeviceTree(): a copy with room to grow, /chosen filled in, packed. */
  Dtb = (VOID *)(UINTN)DeviceTreeLoadAddr;
  if (fdt_open_into (OriginalDtb, Dtb, FA_DT_SIZE) != 0) {
    Print (L"FakeAbl: cannot open the firmware device tree\n");
    return EFI_LOAD_ERROR;
  }
  Node = fdt_path_offset (Dtb, "/chosen");
  if (Node < 0) {
    Node = fdt_add_subnode (Dtb, 0, "chosen");
  }
  fdt_setprop_string (Dtb, Node, "bootargs", CmdLineText);
  fdt_setprop_u64 (Dtb, Node, "linux,initrd-start", RamdiskLoadAddr);
  fdt_setprop_u64 (Dtb, Node, "linux,initrd-end",
                   RamdiskLoadAddr + RamdiskSize + BootconfigSize);
  fdt_pack (Dtb);
  Print (L"FakeAbl: device tree at %lx, %x bytes; handing over\n", DeviceTreeLoadAddr,
         fdt_totalsize (Dtb));

  FreePool (Kernel);
  FreePool (Vendor);
  FreePool (Boot);
  FreePool (CmdLine);
  FreePool (StaticConfig);

  Status = FaShutdownUefiBootServices ();
  if (EFI_ERROR (Status)) {
    return Status;
  }
  FaPreparePlatformHardware ();
  ((LINUX_KERNEL)(UINTN)KernelLoadAddr) ((UINT64)DeviceTreeLoadAddr, 0, 0, 0);
  return EFI_SUCCESS;
}
