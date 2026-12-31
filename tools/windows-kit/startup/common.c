#include "start.h"

typedef void (*exit_function)(void);
struct exit_list { exit_function *first, *last, *end; };
__declspec(dllimport) int _crt_atexit(exit_function);
__declspec(dllimport) int _initialize_onexit_table(struct exit_list *);
__declspec(dllimport) int _register_onexit_function(struct exit_list *, int (*)(void));
__declspec(dllimport) int _execute_onexit_table(struct exit_list *);

// Objects that use floating point refer to this symbol.
int _fltused = 0x9875;

// The linker sorts sections by the text after "$". Each pair of markers
// encloses what other objects contribute between them.
#pragma section(".tls", read, write)
#pragma section(".tls$ZZZ", read, write)
#pragma section(".CRT$XLA", read)
#pragma section(".CRT$XLZ", read)
#pragma section(".CRT$XIA", read)
#pragma section(".CRT$XIZ", read)
#pragma section(".CRT$XCA", read)
#pragma section(".CRT$XCZ", read)

typedef void (*tls_callback)(void *, u32, void *);
typedef int (*c_initializer)(void);
typedef void (*cxx_initializer)(void);
__declspec(allocate(".tls")) char _tls_start = 0;
__declspec(allocate(".tls$ZZZ")) char _tls_end = 0;
__declspec(allocate(".CRT$XLA")) const tls_callback rb_tls_first = 0;
__declspec(allocate(".CRT$XLZ")) const tls_callback rb_tls_last = 0;
__declspec(allocate(".CRT$XIA")) const c_initializer rb_c_first = 0;
__declspec(allocate(".CRT$XIZ")) const c_initializer rb_c_last = 0;
__declspec(allocate(".CRT$XCA")) const cxx_initializer rb_cxx_first = 0;
__declspec(allocate(".CRT$XCZ")) const cxx_initializer rb_cxx_last = 0;

// Windows reads this record to give each thread its copy of .tls and to call
// the callbacks. The linker finds it by name and fills in the alignment.
u32 _tls_index = 0;
struct tls_directory { u64 start, end, index, callbacks; u32 zero_fill, flags; };
const struct tls_directory _tls_used = {
    (u64)&_tls_start, (u64)&_tls_end, (u64)&_tls_index, (u64)(&rb_tls_first + 1), 0, 0
};

int rb_run_initializers(void) {
    // volatile: only the linker knows how many entries lie between the markers.
    for (const c_initializer *volatile p = &rb_c_first + 1; p < &rb_c_last; ++p)
        if (*p) { int failed = (*p)(); if (failed) return failed; }
    for (const cxx_initializer *volatile p = &rb_cxx_first + 1; p < &rb_cxx_last; ++p)
        if (*p) (*p)();
    return 0;
}

static struct exit_list dll_exits;
static int is_dll;
void rb_start_dll_exit_list(void) { is_dll = 1; _initialize_onexit_table(&dll_exits); }
void rb_run_dll_exit_list(void) { _execute_onexit_table(&dll_exits); }
int atexit(exit_function f) {
    return is_dll ? _register_onexit_function(&dll_exits, (int (*)(void))f) : _crt_atexit(f);
}
