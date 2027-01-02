// Checks our startup code from inside. Declarations are written out: no Microsoft headers.
typedef unsigned long long u64; typedef unsigned int u32;
int printf(const char *, ...); int snprintf(char *, u64, const char *, ...); int sprintf(char *, const char *, ...);
int atexit(void (*)(void)); __declspec(dllimport) int strcmp(const char *, const char *); __declspec(dllimport) char *getenv(const char *);
__declspec(dllimport) void *CreateThread(void *, u64, u32 (*)(void *), void *, u32, u32 *);
__declspec(dllimport) u32 WaitForSingleObject(void *, u32); __declspec(dllimport) int CloseHandle(void *);
__declspec(dllimport) void *LoadLibraryA(const char *); __declspec(dllimport) void *GetProcAddress(void *, const char *); __declspec(dllimport) int FreeLibrary(void *);
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); failures++; } else checks++; } while (0)
static int failures, checks;
// Same jump-buffer layout and frame argument as Blood's Win64 export wrapper.
int _setjmp(void *, void *) __attribute__((returns_twice));
void longjmp(void *, int) __attribute__((noreturn));
static int exercise_jump(void) {
    _Alignas(16) unsigned char buffer[256];
    int code = _setjmp(buffer, __builtin_frame_address(0));
    if (code == 0) longjmp(buffer, 19);
    return code;
}
// order of initializers: every C one, then every C++ one, by section name
static int order[4], n_order;
static int c1(void) { order[n_order++] = 1; return 0; }
static int c2(void) { order[n_order++] = 2; return 0; }
static void x1(void) { order[n_order++] = 3; }
static void x2(void) { order[n_order++] = 4; }
#pragma section(".CRT$XIC", read)
#pragma section(".CRT$XIU", read)
#pragma section(".CRT$XCC", read)
#pragma section(".CRT$XCU", read)
#pragma section(".CRT$XLB", read)
__declspec(allocate(".CRT$XIU")) int (*const i2)(void) = c2;
__declspec(allocate(".CRT$XIC")) int (*const i1)(void) = c1;
__declspec(allocate(".CRT$XCU")) void (*const j2)(void) = x2;
__declspec(allocate(".CRT$XCC")) void (*const j1)(void) = x1;
static volatile long attached, detached;
static void on_thread(void *m, u32 reason, void *r) { (void)m; (void)r; if (reason == 2) __sync_fetch_and_add(&attached, 1); if (reason == 3) __sync_fetch_and_add(&detached, 1); }
__declspec(allocate(".CRT$XLB")) void (*const cb)(void *, u32, void *) = on_thread;
// thread-local storage: initial value, zeroed value, 64-byte alignment, separate copies
static __thread int tls_value = 41;
static __thread u64 tls_zero[100];
static __thread __attribute__((aligned(64))) char tls_wide[64] = "wide";
static volatile long tls_bad;
static u32 tls_thread(void *arg) {
    long id = (long)(u64)arg;
    if (tls_value != 41 || tls_zero[99] || ((u64)tls_wide & 63) || strcmp(tls_wide, "wide")) __sync_fetch_and_add(&tls_bad, 1);
    for (int i = 0; i < 1000; i++) { tls_value = (int)id * 1000 + i; tls_zero[99] = (u64)id; if (tls_value != (int)id * 1000 + i || tls_zero[99] != (u64)id) __sync_fetch_and_add(&tls_bad, 1); }
    return 0;
}
// a frame larger than many pages, in a thread whose stack has not been touched yet
__attribute__((noinline)) static u64 big_frame(u64 seed) { volatile char a[600000]; a[0] = (char)seed; a[599999] = 3; a[300000] = 5; return (u64)a[0] + a[599999] + a[300000]; }
static u32 big_thread(void *arg) { *(u64 *)arg = big_frame(7); return 0; }
// registers must survive the probe: values live across a call that needs one
__attribute__((noinline)) static u64 many(u64 a, u64 b, u64 c, u64 d, u64 e) { volatile char pad[70000]; pad[a] = 1; pad[69999] = 2; return a + 10 * b + 100 * c + 1000 * d + 10000 * e + pad[69999]; }
// Call the probe itself. Returns a bit for each register it changed; *low is the last byte it must reach.
u64 probe_direct(u64 size, u64 *low);
__asm__(".text\n.globl probe_direct\nprobe_direct:\n"
    "pushq %rbx\npushq %rbp\npushq %rsi\npushq %rdi\npushq %r12\npushq %r13\npushq %r14\npushq %r15\npushq %rdx\n"
    "movq %rsp, %rbx\nsubq %rcx, %rbx\nmovq %rbx, (%rdx)\n"
    "movq %rcx, %rax\npushq %rax\n"
    "movq $1, %rbx\nmovq $2, %rcx\nmovq $3, %rdx\nmovq $4, %rsi\nmovq $5, %rdi\nmovq $6, %rbp\nmovq $7, %r8\nmovq $8, %r9\nmovq $9, %r12\nmovq $10, %r13\nmovq $11, %r14\nmovq $12, %r15\n"
    "call __chkstk\n"
    "cmpq (%rsp), %rax\nmovl $0, %eax\nje 1f\norl $1, %eax\n1:\n"
    "cmpq $1, %rbx\nje 1f\norl $2, %eax\n1: cmpq $2, %rcx\nje 1f\norl $4, %eax\n1: cmpq $3, %rdx\nje 1f\norl $8, %eax\n1: cmpq $4, %rsi\nje 1f\norl $16, %eax\n1: cmpq $5, %rdi\nje 1f\norl $32, %eax\n1: cmpq $6, %rbp\nje 1f\norl $64, %eax\n"
    "1: cmpq $7, %r8\nje 1f\norl $128, %eax\n1: cmpq $8, %r9\nje 1f\norl $256, %eax\n1: cmpq $9, %r12\nje 1f\norl $512, %eax\n1: cmpq $10, %r13\nje 1f\norl $1024, %eax\n1: cmpq $11, %r14\nje 1f\norl $2048, %eax\n1: cmpq $12, %r15\nje 1f\norl $4096, %eax\n1:\n"
    "addq $16, %rsp\npopq %r15\npopq %r14\npopq %r13\npopq %r12\npopq %rdi\npopq %rsi\npopq %rbp\npopq %rbx\nretq\n");
struct region { void *base, *allocation; u32 allocation_protect, partition; u64 size; u32 state, protect, type, pad; };
__declspec(dllimport) u64 VirtualQuery(const void *, struct region *, u64);
struct probe { u64 size, changed; u32 state, protect; };
static u32 probe_thread(void *arg) {
    struct probe *p = arg; u64 low; struct region r = {0};
    p->changed = probe_direct(p->size, &low);
    VirtualQuery((void *)low, &r, sizeof r); p->state = r.state; p->protect = r.protect;
    return 0;
}
__attribute__((noinline)) static int overflow(int n) { volatile char a[20000]; a[n % 20000] = 1; return overflow(n + 1) + a[0]; }
static void bye2(void) { printf("exit 2\n"); }
static void bye1(void) { printf("exit 1\n"); }
int main(int argc, char **argv, char **env) {
    if (argc > 1 && !strcmp(argv[1], "overflow")) return overflow(1);
    if (argc > 1 && !strcmp(argv[1], "code")) return 77;
    CHECK(exercise_jump() == 19);
    CHECK(n_order == 4 && order[0] == 1 && order[1] == 2 && order[2] == 3 && order[3] == 4);
    CHECK(argc == 6); CHECK(!strcmp(argv[1], "a b")); CHECK(!strcmp(argv[2], "")); CHECK(!strcmp(argv[3], "q\"uote")); CHECK(!strcmp(argv[4], "*.c")); CHECK(!strcmp(argv[5], "back\\slash\\")); CHECK(argv[argc] == 0);
    int found = 0; for (char **e = env; *e; e++) found |= !strcmp(*e, "RB_START=yes"); CHECK(found); CHECK(getenv("RB_START") && !strcmp(getenv("RB_START"), "yes"));
    void *h[32]; for (long i = 0; i < 32; i++) h[i] = CreateThread(0, 0, tls_thread, (void *)(u64)(i + 1), 0, 0);
    for (int i = 0; i < 32; i++) { WaitForSingleObject(h[i], 0xffffffff); CloseHandle(h[i]); }
    CHECK(!tls_bad); CHECK(tls_value == 41); CHECK(attached >= 32); CHECK(detached >= 32);
    u64 got = 0; void *t = CreateThread(0, 1 << 20, big_thread, &got, 0x10000, 0); WaitForSingleObject(t, 0xffffffff); CloseHandle(t); CHECK(got == 15);
    CHECK(many(1, 2, 3, 4, 5) == 54323);
    // Each size gets a fresh stack. Its lowest byte must be ordinary memory, with the guard page below it.
    for (u64 size = 1; size < 700000; size += size < 20000 ? 512 - (size & 1) : 33333) { struct probe p = {size, 0, 0, 0}; void *f = CreateThread(0, 1 << 20, probe_thread, &p, 0x10000, 0); WaitForSingleObject(f, 0xffffffff); CloseHandle(f); if (p.changed || p.state != 0x1000 || p.protect != 4) { printf("FAIL probe %llu: changed %llx state %x protect %x\n", size, p.changed, p.state, p.protect); failures++; break; } }
    checks++;
    char s[64]; CHECK(snprintf(s, sizeof s, "%d %s %.3f %llx", -7, "ok", 2.5, 0xabcdef123ull) == 21 && !strcmp(s, "-7 ok 2.500 abcdef123"));
    CHECK(snprintf(s, 64, "%s-%05d", "n", 42) == 7 && !strcmp(s, "n-00042")); CHECK(snprintf(s, 4, "%s", "longer") == 6 && !strcmp(s, "lon")); CHECK(sprintf(s, "%.17g", 0.1) == 19 && !strcmp(s, "0.10000000000000001"));
    int *log; for (int i = 0; i < 3; i++) { void *m = LoadLibraryA("start_dll.dll"); CHECK(m); if (!m) break; int *(*get)(void) = (int *(*)(void))GetProcAddress(m, "get_log"); int state[4] = {0}; void (*use)(int *) = (void (*)(int *))GetProcAddress(m, "report_to"); log = get(); CHECK(log[0] == 1 && log[1] == 1); use(state); CHECK(FreeLibrary(m)); CHECK(state[0] == 1 && state[1] == 1); }
    atexit(bye1); atexit(bye2);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
