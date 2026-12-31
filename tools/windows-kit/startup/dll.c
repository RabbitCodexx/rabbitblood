#include "start.h"
int DllMain(void *module, u32 reason, void *reserved);
// Used when the library defines no DllMain of its own.
int rb_no_dll_main(void *module, u32 reason, void *reserved) {
    (void)module; (void)reason; (void)reserved;
    return 1;
}
#pragma comment(linker, "/alternatename:DllMain=rb_no_dll_main")

int _DllMainCRTStartup(void *module, u32 reason, void *reserved) {
    enum { DETACH = 0, ATTACH = 1 };
    if (reason == ATTACH) {
        rb_start_dll_exit_list();
        if (rb_run_initializers()) return 0;
    }
    int ok = DllMain(module, reason, reserved);
    // reserved is set when the whole process is ending; Windows then frees everything.
    if ((reason == DETACH && !reserved) || (reason == ATTACH && !ok)) rb_run_dll_exit_list();
    return ok;
}
