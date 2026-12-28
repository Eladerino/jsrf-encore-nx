/* The least <windows.h> that lets src/input/xinput_device.c compile
 * with _WIN32 on a POSIX host (tests/win_keys): the NT vocabulary
 * platform/xbox_winnt.h's Windows branch leans on, and the two
 * performance-counter calls its tick helper is written against
 * (declared, never called here -- nothing in the input layer reads
 * the tick). The real build uses the real SDK; this is test scenery,
 * in the pad_remap fake SDL's spirit. */
#ifndef FAKE_WINDOWS_H
#define FAKE_WINDOWS_H
#include <stdint.h>
typedef uint32_t DWORD;
typedef uint16_t WORD;
typedef uint8_t  BYTE;
typedef int      BOOL;
typedef int32_t  LONG;
typedef uint32_t ULONG;
typedef uint64_t ULONGLONG;
typedef int64_t  LONGLONG;
typedef int16_t  SHORT;
typedef uint16_t USHORT;
typedef int      INT;
typedef unsigned int UINT;
typedef uint8_t  UCHAR;
typedef void    *HANDLE;
typedef intptr_t LONG_PTR;
typedef uintptr_t DWORD_PTR;
typedef union _LARGE_INTEGER {
    struct { DWORD LowPart; LONG HighPart; };
    LONGLONG QuadPart;
} LARGE_INTEGER;
#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
int QueryPerformanceFrequency(LARGE_INTEGER *f);
int QueryPerformanceCounter(LARGE_INTEGER *c);
/* The two result codes the input layer returns, at their SDK values. */
#define ERROR_SUCCESS 0
#define ERROR_DEVICE_NOT_CONNECTED 1167
#endif
