/* Host-test stand-in for MdePkg Uefi.h: only what the BootHookApp core
 * modules use. Never compiled into the EFI application. */
#ifndef __FAKE_UEFI_H__
#define __FAKE_UEFI_H__

#include <stddef.h>
#include <stdint.h>

typedef uint8_t    UINT8;
typedef uint16_t   UINT16;
typedef uint32_t   UINT32;
typedef uint64_t   UINT64;
typedef int8_t     INT8;
typedef int16_t    INT16;
typedef int32_t    INT32;
typedef int64_t    INT64;
typedef uintptr_t  UINTN;
typedef intptr_t   INTN;
typedef uint8_t    BOOLEAN;
typedef void       VOID;
typedef char       CHAR8;

#define IN
#define OUT
#define OPTIONAL
#define CONST     const
#define STATIC    static
#define EFIAPI

#ifndef TRUE
#define TRUE  1
#endif
#ifndef FALSE
#define FALSE 0
#endif

#endif /* __FAKE_UEFI_H__ */
