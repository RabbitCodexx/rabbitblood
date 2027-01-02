// RabbitBlood x64 bridge. Built with no platform or vendor headers.
// Windows x64 has a single calling convention for these non-variadic APIs.
#if !defined(_WIN64) || !defined(__x86_64__) || !defined(__clang__)
#error The RabbitBlood standalone driver archive requires Clang targeting Windows x64
#endif
typedef __SIZE_TYPE__ size_t;
typedef __INT8_TYPE__ int8_t;
typedef __INT32_TYPE__ int32_t;
typedef __UINT8_TYPE__ uint8_t;
typedef __UINT32_TYPE__ uint32_t;
typedef __UINT64_TYPE__ uint64_t;
#define INT32_MAX __INT32_MAX__
#define UINT64_MAX __UINT64_MAX__
#define NULL ((void *)0)
#define WINAPI
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x800u
#define GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS 4u
typedef void *HANDLE;
typedef void *HMODULE;
typedef unsigned long DWORD;
typedef const unsigned short *LPCWSTR;
typedef __INTPTR_TYPE__ (*FARPROC)(void);
typedef struct { void *state; } SRWLOCK;
#define SRWLOCK_INIT {NULL}

__declspec(dllimport) HMODULE LoadLibraryExW(LPCWSTR, HANDLE, DWORD);
__declspec(dllimport) FARPROC GetProcAddress(HMODULE, const char *);
__declspec(dllimport) int FreeLibrary(HMODULE);
__declspec(dllimport) void FreeLibraryAndExitThread(HMODULE, DWORD);
__declspec(dllimport) HMODULE GetModuleHandleW(LPCWSTR);
__declspec(dllimport) int GetModuleHandleExW(DWORD, LPCWSTR, HMODULE *);
__declspec(dllimport) HANDLE CreateThread(void *, size_t, DWORD (*)(void *), void *, DWORD, DWORD *);
__declspec(dllimport) int CloseHandle(HANDLE);
__declspec(dllimport) unsigned char TryAcquireSRWLockExclusive(SRWLOCK *);
__declspec(dllimport) void AcquireSRWLockExclusive(SRWLOCK *);
__declspec(dllimport) void ReleaseSRWLockExclusive(SRWLOCK *);

void *malloc(size_t);
void free(void *);
void *memset(void *, int, size_t);
void *memcpy(void *, const void *, size_t);

// Compiled once into the archive, never loaded from the application's working directory.
static const char sm80[] = {
#embed <sm80.ptx>
    , 0
};
static const char sm89[] = {
#embed <sm89.ptx>
    , 0
};
#ifdef RB_CUDA_LOCAL
// Written by src/prelink.blood into a build directory. Never read a GPU
// program from the application's working directory or a shared user cache.
static _Alignas(16) const unsigned char local_image[] = {
#embed <rabbit-local.cubin>
};
#endif
#define RB_NVIDIA_STANDALONE
// Do not resolve any of these against the legacy multi-backend package.
#define rb_nvidia_prime rb_cuda_prime
#define rb_nvidia_run rb_cuda_run
#define rb_nvidia_close rb_cuda_close
#define rb_nvidia_trim rb_cuda_trim
#include "../../../pkg/gpu/nvidia/direct.c"
