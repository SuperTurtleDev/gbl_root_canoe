/* Host-test stand-in for MdePkg/Library/BaseMemoryLib.h. */
#ifndef __FAKE_BASE_MEMORY_LIB_H__
#define __FAKE_BASE_MEMORY_LIB_H__

#include <Uefi.h>

VOID  CopyMem (OUT VOID *Dst, IN CONST VOID *Src, IN UINTN Len);
VOID  SetMem (OUT VOID *Buf, IN UINTN Len, IN UINT8 Value);
VOID  *ZeroMem (OUT VOID *Buf, IN UINTN Len);
INTN  CompareMem (IN CONST VOID *A, IN CONST VOID *B, IN UINTN Len);

#endif
