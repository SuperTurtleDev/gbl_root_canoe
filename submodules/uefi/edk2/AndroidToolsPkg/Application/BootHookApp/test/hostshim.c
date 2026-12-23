/* Host-test implementation of the EDK2 memory routines the core modules call.
 * Every allocation is tracked so the tests can report leaks. */
#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static long gAllocs = 0;

long BhTestLiveAllocations (void)
{
  return gAllocs;
}

VOID
CopyMem (
  OUT VOID        *Dst,
  IN CONST VOID   *Src,
  IN UINTN        Len
  )
{
  memmove (Dst, Src, Len);
}

VOID
SetMem (
  OUT VOID  *Buf,
  IN UINTN  Len,
  IN UINT8  Value
  )
{
  memset (Buf, Value, Len);
}

VOID *
ZeroMem (
  OUT VOID  *Buf,
  IN UINTN  Len
  )
{
  return memset (Buf, 0, Len);
}

INTN
CompareMem (
  IN CONST VOID  *A,
  IN CONST VOID  *B,
  IN UINTN       Len
  )
{
  return memcmp (A, B, Len);
}

VOID *
AllocatePool (
  IN UINTN  Size
  )
{
  void  *P = malloc (Size ? Size : 1);

  if (P != NULL) {
    gAllocs++;
  }
  return P;
}

VOID *
AllocateZeroPool (
  IN UINTN  Size
  )
{
  void  *P = calloc (1, Size ? Size : 1);

  if (P != NULL) {
    gAllocs++;
  }
  return P;
}

VOID *
ReallocatePool (
  IN UINTN  OldSize,
  IN UINTN  NewSize,
  IN VOID   *Old
  )
{
  void  *P = realloc (Old, NewSize ? NewSize : 1);

  (void)OldSize;
  if (P == NULL && NewSize == 0) {
    /* realloc(p, 0) may free and return NULL; nothing to track then. */
    if (Old != NULL) {
      gAllocs--;
    }
  } else if (P != NULL && Old == NULL) {
    gAllocs++;
  }
  return P;
}

VOID
FreePool (
  IN VOID  *Buf
  )
{
  if (Buf != NULL) {
    gAllocs--;
  }
  free (Buf);
}
