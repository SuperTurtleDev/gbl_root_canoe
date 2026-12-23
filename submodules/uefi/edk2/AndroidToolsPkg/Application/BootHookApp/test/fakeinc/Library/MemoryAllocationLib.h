/* Host-test stand-in for MdePkg/Library/MemoryAllocationLib.h. */
#ifndef __FAKE_MEMORY_ALLOCATION_LIB_H__
#define __FAKE_MEMORY_ALLOCATION_LIB_H__

#include <Uefi.h>

VOID  *AllocatePool (IN UINTN Size);
VOID  *AllocateZeroPool (IN UINTN Size);
VOID  *ReallocatePool (IN UINTN OldSize, IN UINTN NewSize, IN VOID *Old);
VOID  FreePool (IN VOID *Buf);

#endif
