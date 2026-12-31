// ucrtbase.dll exports one entry for each kind of formatted output. The names
// that programs call are defined here.
typedef unsigned long long u64;
typedef __builtin_va_list va_list;
__declspec(dllimport) void *__acrt_iob_func(unsigned);
__declspec(dllimport) int __stdio_common_vfprintf(u64, void *, const char *, void *, va_list);
__declspec(dllimport) int __stdio_common_vsprintf(u64, char *, u64, const char *, void *, va_list);

int vfprintf(void *stream, const char *format, va_list args) {
    return __stdio_common_vfprintf(0, stream, format, 0, args);
}
int vprintf(const char *format, va_list args) { return vfprintf(__acrt_iob_func(1), format, args); }
int vsnprintf(char *out, u64 size, const char *format, va_list args) {
    // Option 2 asks for C99 behavior: always end with NUL, return the full length.
    int n = __stdio_common_vsprintf(2, out, size, format, 0, args);
    return n < 0 ? -1 : n;
}
#define FORWARD(call) va_list args; __builtin_va_start(args, format); int n = call; __builtin_va_end(args); return n
int fprintf(void *stream, const char *format, ...) { FORWARD(vfprintf(stream, format, args)); }
int printf(const char *format, ...) { FORWARD(vprintf(format, args)); }
int snprintf(char *out, u64 size, const char *format, ...) { FORWARD(vsnprintf(out, size, format, args)); }
int sprintf(char *out, const char *format, ...) { FORWARD(vsnprintf(out, ~0ull, format, args)); }
