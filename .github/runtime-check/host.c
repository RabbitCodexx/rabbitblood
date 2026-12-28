/* Foreign caller for the Blood shared library. No Blood headers or runtime
   initialization on the host side. Exercise repeated entry and exit. */
#include <stdint.h>
#include <stdio.h>

#if defined(expect_arm64) && !defined(__aarch64__) && !defined(_M_ARM64)
#error Expected native ARM64
#endif
#if defined(expect_x64) && !defined(__x86_64__) && !defined(_M_X64)
#error Expected native x64
#endif

extern uint64_t rb_capacity(uint64_t);

int main(void) {
    const uint64_t last = UINT64_C(18422007487770528083);
    const uint64_t cases[][2] = {
        {0, 0}, {1, 50}, {16383, 16432}, {16384, 16433}, {16385, 16456},
        {last - 1, UINT64_MAX - 1}, {last, UINT64_MAX}, {last + 1, 0},
        {UINT64_MAX, 0}, {1, 50}
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        if (rb_capacity(cases[i][0]) != cases[i][1]) {
            fprintf(stderr, "rb_capacity case %u failed\n", i);
            return 1;
        }
    }
    puts("rb_capacity passed 10 foreign calls");
    return 0;
}
