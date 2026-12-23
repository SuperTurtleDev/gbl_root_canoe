/** @file
 *  BootHookApp - runs the stock ABL and hands Linux an initrd that carries a
 *  root payload.
 *
 *  The ABL image is not patched. The application reads what it needs from its
 *  own directory (the payload init, the modules in kmod, and the stock
 *  abl_<slot>.img),
 *  installs an ExitBootServices hook, and starts the LinuxLoader.efi found in
 *  the ABL image. When the ABL has prepared the boot and is about to leave the
 *  firmware, the hook takes the initrd the ABL assembled, builds a new one
 *  with two cpio archives inserted in front of the bootconfig, points the
 *  device tree at it, and lets the ABL continue. The kernel then runs the
 *  payload's init in place of the original one; it loads the modules, execs
 *  the original (kept as /init.real), and is never seen again.
 *
 *  "abl_a.img" / "abl_b.img" must sit next to this application, holding the
 *  stock ABL of the slot that is active, dumped as it is.
 *
 *  Load options: --noroot leaves the initrd alone; --slot=a or --slot=b
 *  overrides the slot detection.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiApplicationEntryPoint.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/DevicePath.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <Guid/FileInfo.h>
#include <Uefi/UefiGpt.h>

#include "BhAbl.h"
#include "BhCpio.h"
#include "BhFdt.h"
#include "BhInitrd.h"
#include "BhUtil.h"

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a)  (sizeof (a) / sizeof ((a)[0]))
#endif

/* GPT partition attributes, as BootImage.h defines them */
#define BH_ATT_ACTIVE         (1ULL << 50)
#define BH_ATT_PRIORITY_BIT   48
#define BH_ATT_PRIORITY_MASK  0x3ULL

#define BH_MAX_MODULES      128
#define BH_MODULE_NAME_MAX  56     /* leaves room for "kmod/" in a cpio name */
#define BH_OPTION_MAX       128

typedef struct {
  BOOLEAN  NoRoot;
  CHAR8    Slot;     /* 'a' or 'b'; 0 to detect the slot */
} BH_OPTIONS;

typedef struct {
  CHAR8  Name[BH_MODULE_NAME_MAX];   /* file name, ".ko" included */
} BH_MODULE;

STATIC EFI_EXIT_BOOT_SERVICES  mOriginalExitBootServices;
STATIC VOID                   *mPayload;      /* cpio archive A, ready to go */
STATIC UINTN                   mPayloadSize;

/* ---- load options ---- */

STATIC
VOID
BhParseOptions (
  IN OUT BH_OPTIONS  *Options
  )
{
  EFI_LOADED_IMAGE_PROTOCOL  *Loaded;
  CHAR16                      Text[BH_OPTION_MAX];
  UINTN                       Length;
  UINTN                       Index;
  CONST CHAR16                *At;

  SetMem (Options, sizeof (*Options), 0);
  if (EFI_ERROR (gBS->HandleProtocol (gImageHandle, &gEfiLoadedImageProtocolGuid,
                                      (VOID **)&Loaded)) ||
      Loaded->LoadOptions == NULL || Loaded->LoadOptionsSize < sizeof (CHAR16))
  {
    return;
  }
  Length = Loaded->LoadOptionsSize / sizeof (CHAR16);
  if (Length >= BH_OPTION_MAX) {
    Length = BH_OPTION_MAX - 1;
  }
  CopyMem (Text, Loaded->LoadOptions, Length * sizeof (CHAR16));
  Text[Length] = L'\0';
  for (Index = 0; Index < Length && Text[Index] != L'\0'; Index++) {
    ;
  }
  At = Text;
  while (*At != L'\0') {
    UINTN  Size = 0;

    while (*At == L' ' || *At == L'\t') {
      At++;
    }
    while (At[Size] != L'\0' && At[Size] != L' ' && At[Size] != L'\t') {
      Size++;
    }
    if (Size != 0) {
#define BH_IS_OPTION(Option) \
  (Size == ARRAY_SIZE (Option) - 1 && CompareMem (At, Option, Size * sizeof (CHAR16)) == 0)
      if (BH_IS_OPTION (L"--noroot")) {
        Options->NoRoot = TRUE;
      } else if (BH_IS_OPTION (L"--slot=a")) {
        Options->Slot = 'a';
      } else if (BH_IS_OPTION (L"--slot=b")) {
        Options->Slot = 'b';
      }
#undef BH_IS_OPTION
    }
    At += Size;
  }
}

/* ---- files next to this application ---- */

/* The directory we were started from: the file path of our own device path
 *  without its last component. Empty when that is not a file on a volume. */
STATIC
VOID
BhOwnDirectory (
  IN CONST EFI_DEVICE_PATH_PROTOCOL  *FilePath,
  OUT CHAR16                         *Path,
  IN UINTN                           Capacity
  )
{
  CONST FILEPATH_DEVICE_PATH  *Node;
  UINTN                       Used = 0;
  INTN                        LastSeparator = -1;
  UINTN                       Index;

  for (Node = (CONST VOID *)FilePath;
       !IsDevicePathEnd (Node) && DevicePathType (Node) == MEDIA_DEVICE_PATH &&
       DevicePathSubType (Node) == MEDIA_FILEPATH_DP;
       Node = (CONST VOID *)NextDevicePathNode ((CONST VOID *)Node))
  {
    for (Index = 0; Node->PathName[Index] != L'\0'; Index++) {
      if (Used + 1 >= Capacity) {
        break;
      }
      if (Node->PathName[Index] == L'\\') {
        LastSeparator = (INTN)Used;
      }
      Path[Used++] = Node->PathName[Index];
    }
  }
  Path[Used] = L'\0';
  if (LastSeparator < 0) {
    Path[0] = L'\0';
  } else {
    Path[LastSeparator] = L'\0';
  }
}

STATIC
EFI_STATUS
BhOpenDirectory (
  OUT EFI_FILE  **Directory
  )
{
  EFI_LOADED_IMAGE_PROTOCOL        *Loaded;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL   *FileSystem;
  EFI_FILE                          *Root;
  EFI_FILE                          *Own = NULL;
  EFI_STATUS                        Status;
  CHAR16                            Path[256];

  *Directory = NULL;
  Status = gBS->HandleProtocol (gImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid,
                                (VOID **)&FileSystem);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = FileSystem->OpenVolume (FileSystem, &Root);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  BhOwnDirectory (Loaded->FilePath, Path, ARRAY_SIZE (Path));
  if (Path[0] != L'\0') {
    if (EFI_ERROR (Root->Open (Root, &Own, Path, EFI_FILE_MODE_READ, 0))) {
      Own = NULL;
    }
  }
  Root->Close (Root);
  if (Own == NULL) {
    /* Not started from a file on this volume: look in its root instead. */
    Status = FileSystem->OpenVolume (FileSystem, &Own);
  }
  *Directory = Own;
  return Status;
}

/* Reads a whole file. An empty file is an error: nothing we load may be. */
STATIC
EFI_STATUS
BhReadFile (
  IN EFI_FILE     *Directory,
  IN CONST CHAR16 *Name,
  OUT VOID        **Data,
  OUT UINTN       *Size
  )
{
  EFI_FILE      *File;
  EFI_FILE_INFO *Info;
  VOID          *Buffer = NULL;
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
    if (FileSize == 0 || FileSize > MAX_UINT32) {
      Status = EFI_BAD_BUFFER_SIZE;
    } else {
      Buffer = AllocatePool (FileSize);
      if (Buffer == NULL) {
        Status = EFI_OUT_OF_RESOURCES;
      } else {
        Length = FileSize;
        Status = File->Read (File, &Length, Buffer);
        if (!EFI_ERROR (Status) && Length != FileSize) {
          Status = EFI_DEVICE_ERROR;
        }
      }
    }
  }
  File->Close (File);
  if (EFI_ERROR (Status) && Buffer != NULL) {
    FreePool (Buffer);
    Buffer = NULL;
  }
  *Data = Buffer;
  *Size = (Buffer != NULL) ? FileSize : 0;
  return Status;
}

STATIC
BOOLEAN
BhFileExists (
  IN EFI_FILE     *Directory,
  IN CONST CHAR16 *Name
  )
{
  EFI_FILE    *File;
  EFI_STATUS  Status;

  Status = Directory->Open (Directory, &File, (CHAR16 *)Name, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status)) {
    return FALSE;
  }
  File->Close (File);
  return TRUE;
}

/* ---- the slot ---- */

/* The GPT attributes of the boot partition of one slot. */
STATIC
BOOLEAN
BhBootAttributes (
  IN CONST CHAR16  *Suffix,
  OUT UINT64       *Attributes
  )
{
  EFI_HANDLE           *Handles;
  EFI_PARTITION_ENTRY  *Entry;
  UINTN                Count;
  UINTN                Index;
  BOOLEAN              Found = FALSE;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPartitionRecordGuid, NULL,
                                          &Count, &Handles)))
  {
    return FALSE;
  }
  for (Index = 0; Index < Count && !Found; Index++) {
    if (!EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiPartitionRecordGuid,
                                         (VOID **)&Entry)) &&
        StrCmp (Entry->PartitionName, (CHAR16 *)Suffix) == 0)
    {
      *Attributes = Entry->Attributes;
      Found       = TRUE;
    }
  }
  FreePool (Handles);
  return Found;
}

/* What GetActiveSlot() does: the variable when there is one, else the active
 *  slot with the highest priority; and in the end only a slot we hold an image
 *  of. */
STATIC
CHAR8
BhPickSlot (
  IN CHAR8     Preferred,
  IN EFI_FILE  *Directory
  )
{
  STATIC CONST CHAR16  *Names[2] = { L"boot_a", L"boot_b" };
  CHAR16                Suffix[3];
  UINT64                Attributes;
  UINT64                Priority;
  UINT64                BestPriority = 0;
  UINTN                 Length;
  UINTN                 Slot;
  CHAR8                 Best = 0;
  CHAR16                Name[16];

  if (Preferred != 0) {
    return Preferred;
  }
  Length = sizeof (Suffix);
  if (gRT->GetVariable (L"ActiveSlot", &gQcomTokenSpaceGuid, NULL, &Length, Suffix) ==
        EFI_SUCCESS && Length == sizeof (Suffix) && Suffix[0] == L'_' &&
      (Suffix[1] == L'a' || Suffix[1] == L'b'))
  {
    return (CHAR8)Suffix[1];
  }
  for (Slot = 0; Slot < 2; Slot++) {
    if (!BhBootAttributes (Names[Slot], &Attributes)) {
      continue;
    }
    Priority = (Attributes >> BH_ATT_PRIORITY_BIT) & BH_ATT_PRIORITY_MASK;
    /* A slot of priority 0 never wins and a tie goes to the slot seen first,
     * exactly as in the ABL. */
    if ((Attributes & BH_ATT_ACTIVE) != 0 && Priority > BestPriority) {
      Best         = (CHAR8)('a' + Slot);
      BestPriority = Priority;
    }
  }
  if (Best != 0) {
    UnicodeSPrint (Name, sizeof (Name), L"abl_%c.img", (CHAR16)Best);
    if (BhFileExists (Directory, Name)) {
      return Best;
    }
  }
  /* The attributes said nothing useful, or that image is missing. */
  if (BhFileExists (Directory, L"abl_a.img")) {
    return 'a';
  }
  if (BhFileExists (Directory, L"abl_b.img")) {
    return 'b';
  }
  return 0;
}

/* ---- payload ---- */

/* Every *.ko in kmod, regular files only, in name order. */
STATIC
EFI_STATUS
BhListModules (
  IN EFI_FILE     *Directory,
  OUT BH_MODULE   *Modules,
  IN OUT UINTN    *Count
  )
{
  EFI_FILE      *Kmods;
  EFI_FILE_INFO *Info;
  UINT8         *Buffer;
  UINTN         BufferSize = 4096;
  UINTN         Found = 0;
  UINTN         Length;
  UINTN         Index;
  UINTN         Position;
  CHAR8         Name[BH_MODULE_NAME_MAX];
  EFI_STATUS    Status;

  Status = Directory->Open (Directory, &Kmods, L"kmod", EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status)) {
    *Count = 0;
    return Status;
  }
  Buffer = AllocatePool (BufferSize);
  if (Buffer == NULL) {
    Kmods->Close (Kmods);
    *Count = 0;
    return EFI_OUT_OF_RESOURCES;
  }
  for (;;) {
    Length = BufferSize;
    Status = Kmods->Read (Kmods, &Length, Buffer);
    if (Status == EFI_BUFFER_TOO_SMALL) {
      FreePool (Buffer);
      BufferSize = Length;
      Buffer     = AllocatePool (BufferSize);
      if (Buffer == NULL) {
        Status = EFI_OUT_OF_RESOURCES;
        break;
      }
      continue;
    }
    if (EFI_ERROR (Status)) {
      break;
    }
    if (Length == 0) {
      Status = EFI_SUCCESS;      /* end of the listing */
      break;
    }
    Info = (EFI_FILE_INFO *)Buffer;
    Length = StrLen (Info->FileName);
    if ((Info->Attribute & EFI_FILE_DIRECTORY) != 0 || Info->FileSize == 0 ||
        Info->FileSize > MAX_UINT32 || Length <= 3 || Length >= BH_MODULE_NAME_MAX ||
        Info->FileName[Length - 3] != L'.' || Info->FileName[Length - 2] != L'k' ||
        Info->FileName[Length - 1] != L'o' || Found == *Count)
    {
      continue;
    }
    UnicodeStrToAsciiStrS (Info->FileName, Name, sizeof (Name));
    for (Position = 0; Position < Found; Position++) {
      if (AsciiStrCmp (Modules[Position].Name, Name) > 0) {
        break;
      }
    }
    for (Index = Found; Index > Position; Index--) {
      CopyMem (&Modules[Index], &Modules[Index - 1], sizeof (*Modules));
    }
    CopyMem (Modules[Position].Name, Name, sizeof (Name));
    Found++;
  }
  FreePool (Buffer);
  Kmods->Close (Kmods);
  *Count = Found;
  return Status;
}

/* Archive A: the hook as /init, behind a symlink that makes sure it gets an
 *  inode of its own, and the modules under /kmod. */
STATIC
BOOLEAN
BhBuildPayload (
  IN EFI_FILE  *Directory,
  OUT VOID    **Payload,
  OUT UINTN    *PayloadSize
  )
{
  BH_MODULE        *Modules;
  UINTN            Count = BH_MAX_MODULES;
  UINTN            Index;
  UINTN            I;
  UINT8           *Init;
  UINTN            InitSize;
  UINT8           *Data;
  UINTN            Size;
  CHAR16           Path[BH_MODULE_NAME_MAX + 8];
  CHAR8            Entry[BH_MODULE_NAME_MAX + 8];
  BH_CPIO_WRITER   Archive;
  EFI_STATUS       Status;

  Status = BhReadFile (Directory, L"init", (VOID **)&Init, &InitSize);
  if (EFI_ERROR (Status)) {
    Print (L"BootHook: cannot read init: %r\n", Status);
    return FALSE;
  }
  Modules = AllocateZeroPool (BH_MAX_MODULES * sizeof (*Modules));
  if (Modules == NULL) {
    FreePool (Init);
    return FALSE;
  }
  Status = BhListModules (Directory, Modules, &Count);
  if (EFI_ERROR (Status) && Status != EFI_NOT_FOUND) {
    Print (L"BootHook: kmod not listed: %r\n", Status);
  }

  BhCpioWriterInit (&Archive);
  BhCpioWriterAdd (&Archive, "init", S_IFLNK | 0777, 0, 0, 1, "x", 2);
  BhCpioWriterAdd (&Archive, "init", S_IFREG | 0755, 0, 0, 1, Init, (UINT32)InitSize);
  BhCpioWriterAdd (&Archive, "kmod", S_IFDIR | 0755, 0, 0, 2, NULL, 0);
  for (Index = 0; Index < Count && !Archive.Failed; Index++) {
    StrCpyS (Path, ARRAY_SIZE (Path), L"kmod\\");
    for (I = 0; Modules[Index].Name[I] != '\0'; I++) {
      Path[sizeof ("kmod\\") - 1 + I] = (CHAR16)Modules[Index].Name[I];
    }
    Path[sizeof ("kmod\\") - 1 + I] = L'\0';
    Status = BhReadFile (Directory, Path, (VOID **)&Data, &Size);
    if (EFI_ERROR (Status)) {
      Print (L"BootHook: cannot read %s: %r\n", Path, Status);
      continue;
    }
    AsciiStrCpyS (Entry, sizeof (Entry), "kmod/");
    AsciiStrCatS (Entry, sizeof (Entry), Modules[Index].Name);
    BhCpioWriterAdd (&Archive, Entry, S_IFREG | 0644, 0, 0, 1, Data, (UINT32)Size);
    FreePool (Data);
  }
  /* The parameters of kernelsu.ko, when a ksu_config sits next to us: the file
   * KernelSU's boot-patch writes, which the payload init passes on. */
  if (!Archive.Failed) {
    Status = BhReadFile (Directory, L"ksu_config", (VOID **)&Data, &Size);
    if (!EFI_ERROR (Status)) {
      BhCpioWriterAdd (&Archive, "ksu_config", S_IFREG | 0644, 0, 0, 1, Data, (UINT32)Size);
      FreePool (Data);
    }
  }
  BhCpioWriterFinish (&Archive);
  FreePool (Init);
  FreePool (Modules);
  if (Archive.Failed) {
    BhCpioWriterFree (&Archive);
    Print (L"BootHook: out of memory while building the payload\n");
    return FALSE;
  }
  *Payload     = Archive.Data;
  *PayloadSize = Archive.Size;
  return TRUE;
}

/* ---- the hook ---- */

/* The key of the memory map as it is now; what the hook did changed it. The
 *  buffer stays allocated: freeing it would change the map once more. */
STATIC
UINTN
BhFreshMapKey (
  IN UINTN  Fallback
  )
{
  EFI_MEMORY_DESCRIPTOR  *Map;
  UINTN                  Size = 0;
  UINTN                  Key = 0;
  UINTN                  DescriptorSize;
  UINT32                 Version;

  if (gBS->GetMemoryMap (&Size, NULL, &Key, &DescriptorSize, &Version) !=
      EFI_BUFFER_TOO_SMALL)
  {
    return Fallback;
  }
  Map = AllocatePool (Size + 4 * DescriptorSize);
  if (Map == NULL) {
    return Fallback;
  }
  if (EFI_ERROR (gBS->GetMemoryMap (&Size, Map, &Key, &DescriptorSize, &Version))) {
    return Fallback;
  }
  return Key;
}

/* Everything happens while the caller believes it is calling ExitBootServices. */
STATIC
VOID
BhInject (
  VOID
  )
{
  BH_INITRD_RANGE   Range;
  BH_INITRD_INIT    Init;
  BH_CPIO_WRITER    InitReal;
  VOID             *Fdt;
  UINT8            *Old;
  UINT8            *New;
  UINTN             Size;
  UINTN             BootconfigOffset;
  UINTN             NewSize;
  EFI_PHYSICAL_ADDRESS  Address;

  Fdt = BhFdtLocate (&Range);
  if (Fdt == NULL) {
    Print (L"BootHook: nothing to hook, booting the ABL's initrd\n");
    return;
  }
  Old  = (UINT8 *)(UINTN)Range.Start;
  Size = (UINTN)(Range.End - Range.Start);
  if (!BhInitrdFindBootconfig (Old, Size, &BootconfigOffset)) {
    Print (L"BootHook: the bootconfig does not check out, initrd left alone\n");
    return;
  }
  if (!BhInitrdScan (Old, BootconfigOffset, &Init)) {
    Print (L"BootHook: initrd is not one I can take apart, left alone\n");
    return;
  }
  if (!BhInitrdBuildInitReal (&Init, &InitReal)) {
    Print (L"BootHook: out of memory, initrd left alone\n");
    BhInitrdInitClear (&Init);
    return;
  }
  NewSize = BhInitrdNewSize (Size, BootconfigOffset, mPayloadSize, InitReal.Size);
  Address = 0;
  if (EFI_ERROR (gBS->AllocatePages (AllocateAnyPages, EfiBootServicesData,
                                     EFI_SIZE_TO_PAGES (NewSize), &Address))) {
    Address = 0;
  }
  New = (UINT8 *)(UINTN)Address;
  if (New != NULL) {
    /* The original stays where it is, untouched. */
    BhInitrdAssemble (New, Old, Size, BootconfigOffset, mPayload, mPayloadSize,
                      InitReal.Data, InitReal.Size);
    if (!BhFdtSetInitrd (Fdt, (UINT64)(UINTN)New, (UINT64)(UINTN)New + NewSize)) {
      Print (L"BootHook: device tree not updated, initrd left alone\n");
      FreePages (New, EFI_SIZE_TO_PAGES (NewSize));
    }
  } else {
    Print (L"BootHook: no room for the hooked initrd, initrd left alone\n");
  }
  BhCpioWriterFree (&InitReal);
  BhInitrdInitClear (&Init);
}

STATIC
EFI_STATUS
EFIAPI
BhExitBootServices (
  IN EFI_HANDLE  ImageHandle,
  IN UINTN       MapKey
  )
{
  /* One shot: the real service goes back before anything else happens. */
  gBS->ExitBootServices   = mOriginalExitBootServices;
  gBS->Hdr.CRC32          = 0;
  gBS->CalculateCrc32 ((UINT8 *)gBS, gBS->Hdr.HeaderSize, &gBS->Hdr.CRC32);
  BhInject ();
  return mOriginalExitBootServices (ImageHandle, BhFreshMapKey (MapKey));
}

STATIC
VOID
BhArmHook (
  VOID
  )
{
  mOriginalExitBootServices  = gBS->ExitBootServices;
  gBS->ExitBootServices      = BhExitBootServices;
  gBS->Hdr.CRC32             = 0;
  (VOID)gBS->CalculateCrc32 ((UINT8 *)gBS, gBS->Hdr.HeaderSize, &gBS->Hdr.CRC32);
}

STATIC
VOID
BhDisarmHook (
  VOID
  )
{
  if (gBS->ExitBootServices == BhExitBootServices) {
    gBS->ExitBootServices = mOriginalExitBootServices;
    gBS->Hdr.CRC32        = 0;
    gBS->CalculateCrc32 ((UINT8 *)gBS, gBS->Hdr.HeaderSize, &gBS->Hdr.CRC32);
  }
}

/* ---- entry point ---- */

EFI_STATUS
EFIAPI
BootHookAppEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS    Status;
  BH_OPTIONS    Options;
  EFI_FILE     *Directory = NULL;
  EFI_HANDLE    AblHandle;
  UINT8        *Image = NULL;
  UINTN         ImageSize;
  BH_ABL_IMAGE  Abl;
  CHAR16        Name[16];
  CHAR16       *ExitData;
  UINTN         ExitDataSize;

  BhParseOptions (&Options);
  Status = BhOpenDirectory (&Directory);
  if (EFI_ERROR (Status)) {
    Print (L"BootHook: no file system to load from: %r\n", Status);
    return Status;
  }
  Options.Slot = BhPickSlot (Options.Slot, Directory);
  if (Options.Slot == 0) {
    Print (L"BootHook: no abl_a.img or abl_b.img next to me\n");
    Directory->Close (Directory);
    return EFI_NOT_FOUND;
  }
  UnicodeSPrint (Name, sizeof (Name), L"abl_%c.img", (CHAR16)Options.Slot);
  Status = BhReadFile (Directory, Name, (VOID **)&Image, &ImageSize);
  if (EFI_ERROR (Status)) {
    Print (L"BootHook: cannot read %s: %r\n", Name, Status);
    Directory->Close (Directory);
    return Status;
  }
  if (!BhAblExtract (Image, ImageSize, &Abl)) {
    Print (L"BootHook: %s holds no ABL application\n", Name);
    FreePool (Image);
    Directory->Close (Directory);
    return EFI_LOAD_ERROR;
  }
  /* Nothing is said while all goes well: only a failure reaches the console. */
  if (!Options.NoRoot && BhBuildPayload (Directory, &mPayload, &mPayloadSize)) {
    BhArmHook ();
  }
  Directory->Close (Directory);

  Status = gBS->LoadImage (FALSE, ImageHandle, NULL, Abl.Pe, Abl.PeSize, &AblHandle);
  /* LoadImage() has copied the image by now. */
  if (Abl.Owner != NULL) {
    FreePool (Abl.Owner);
  }
  FreePool (Image);
  if (EFI_ERROR (Status)) {
    Print (L"BootHook: cannot load the ABL: %r\n", Status);
    BhDisarmHook ();
    return Status;
  }
  ExitData     = NULL;
  ExitDataSize = 0;
  Status = gBS->StartImage (AblHandle, &ExitDataSize, &ExitData);
  if (ExitData != NULL) {
    FreePool (ExitData);
  }

  /* Only reached when the ABL returned instead of booting. */
  Print (L"BootHook: the ABL returned: %r\n", Status);
  BhDisarmHook ();
  gBS->UnloadImage (AblHandle);
  return Status;
}
