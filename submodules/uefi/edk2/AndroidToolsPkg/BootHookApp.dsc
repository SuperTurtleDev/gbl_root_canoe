#/** @file
#  BootHookApp platform description. Builds the standalone BootHookApp UEFI
#  application and its FakeAbl test stand-in. Kept separate from
#  AndroidToolsPkg.dsc so the CI-built `tools` target does not build the
#  bootkit or its cross-compiled init payload.
#
#  Build with, for example:
#    build -p AndroidToolsPkg/BootHookApp.dsc -a AARCH64 -b RELEASE
#
#  Copyright (c) 2026, contributors to the canoe ABL tree.
#  SPDX-License-Identifier: BSD-3-Clause
#**/

################################################################################
#
# Defines Section
#
################################################################################
[Defines]
  PLATFORM_NAME                  = BootHookApp
  PLATFORM_GUID                  = 7E2C4A91-5D38-4B6F-8A10-3C9E7B1D4F62
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
  OUTPUT_DIRECTORY               = Build/BootHookApp
  SUPPORTED_ARCHITECTURES        = ARM|AARCH64
  BUILD_TARGETS                  = DEBUG|RELEASE
  SKUID_IDENTIFIER               = DEFAULT

################################################################################
#
# Library Class mappings - standard EDK2 implementations only.
#
################################################################################
[LibraryClasses]
  UefiApplicationEntryPoint|MdePkg/Library/UefiApplicationEntryPoint/UefiApplicationEntryPoint.inf
  UefiBootServicesTableLib|MdePkg/Library/UefiBootServicesTableLib/UefiBootServicesTableLib.inf
  UefiRuntimeServicesTableLib|MdePkg/Library/UefiRuntimeServicesTableLib/UefiRuntimeServicesTableLib.inf
  UefiLib|MdePkg/Library/UefiLib/UefiLib.inf
  BaseLib|MdePkg/Library/BaseLib/BaseLib.inf
  BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
  BaseMemoryLibOptDxe|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
  MemoryAllocationLib|MdePkg/Library/UefiMemoryAllocationLib/UefiMemoryAllocationLib.inf
  DebugLib|MdePkg/Library/UefiDebugLibConOut/UefiDebugLibConOut.inf
  DebugPrintErrorLevelLib|MdePkg/Library/BaseDebugPrintErrorLevelLib/BaseDebugPrintErrorLevelLib.inf
  PrintLib|MdePkg/Library/BasePrintLib/BasePrintLib.inf
  DevicePathLib|MdePkg/Library/UefiDevicePathLib/UefiDevicePathLib.inf
  PcdLib|MdePkg/Library/BasePcdLibNull/BasePcdLibNull.inf
  FdtLib|EmbeddedPkg/Library/FdtLib/FdtLib.inf

[LibraryClasses.ARM]
  ArmLib|ArmPkg/Library/ArmLib/ArmBaseLib.inf
  NULL|ArmPkg/Library/CompilerIntrinsicsLib/CompilerIntrinsicsLib.inf

[LibraryClasses.AARCH64]
  ArmLib|ArmPkg/Library/ArmLib/ArmBaseLib.inf
  NULL|ArmPkg/Library/CompilerIntrinsicsLib/CompilerIntrinsicsLib.inf

################################################################################
#
# Build Options
#
# Mirror QcomModulePkg.dsc's link flags exactly (see AndroidToolsPkg.dsc).
#
################################################################################
[BuildOptions]
  *_CLANG35_AARCH64_DLINK_FLAGS = -Wl,-Ttext=0x0
  *_CLANG35_AARCH64_DLINK_FLAGS = $(CLANG_EXTRA_DLINK_FLAGS)

################################################################################
#
# Components
#
################################################################################
[Components.common]
  AndroidToolsPkg/Application/BootHookApp/BootHookApp.inf {
    <LibraryClasses>
      NULL|MdeModulePkg/Library/LzmaCustomDecompressLib/LzmaDecompressLib.inf
  }
  # ABL stand-in for the BootHookApp QEMU test; see BootHookApp/test/qemu.
  AndroidToolsPkg/Application/BootHookApp/test/qemu/FakeAbl/FakeAbl.inf
