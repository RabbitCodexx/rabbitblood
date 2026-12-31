typedef unsigned int u32; int atexit(void (*)(void));
static int log[4]; static int *outside;
static int init(void) { log[0]++; return 0; }
#pragma section(".CRT$XIU", read)
__declspec(allocate(".CRT$XIU")) int (*const i)(void) = init;
static void at_unload(void) { if (outside) outside[0]++; }
__declspec(dllexport) int *get_log(void) { return log; }
__declspec(dllexport) void report_to(int *p) { outside = p; atexit(at_unload); }
int DllMain(void *m, u32 reason, void *r) { (void)m; (void)r; if (reason == 1) log[1]++; if (reason == 0 && outside) outside[1]++; return 1; }
