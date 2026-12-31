#include "start.h"
__declspec(dllimport) void _set_app_type(int);
__declspec(dllimport) int _configure_narrow_argv(int);
__declspec(dllimport) int _initialize_narrow_environment(void);
__declspec(dllimport) int *__p___argc(void);
__declspec(dllimport) char ***__p___argv(void);
__declspec(dllimport) char ***__p__environ(void);
__declspec(dllimport) __declspec(noreturn) void exit(int);
int main(int, char **, char **);

static void start(int app_type) {
    _set_app_type(app_type);
    int failed = _configure_narrow_argv(1); // split arguments, do not expand wildcards
    if (!failed) failed = _initialize_narrow_environment();
    if (!failed) failed = rb_run_initializers();
    if (failed) exit(failed);
    exit(main(*__p___argc(), *__p___argv(), *__p__environ()));
}
void mainCRTStartup(void) { start(1); }    // console program
void WinMainCRTStartup(void) { start(2); } // window program, same main
