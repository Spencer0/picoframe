// The arithmetic and copying that the compiler asks for by name, so that nothing but clang and lld
// is needed to build this. The emulator runs check it.
#include "hw.h"

static inline int top_zeros(uint64_t v) { return (int)(v >> 32) ? __builtin_clz((uint32_t)(v >> 32)) : 32 + __builtin_clz((uint32_t)v | 1); }

uint64_t divide(uint64_t n, uint64_t d, uint64_t *rest) {
    uint64_t q = 0;
    if (!d) return *rest = n, 0;
    if (!(d >> 32) && !(n >> 32)) {
        uint32_t a = (uint32_t)n, b = (uint32_t)d;
        return *rest = a % b, a / b;
    }
    if (!(d >> 16)) { // 16 bits at a time
        uint32_t b = (uint32_t)d, r = 0;
        for (int s = 48; s >= 0; s -= 16) {
            uint32_t a = r << 16 | (uint32_t)(n >> s & 0xffff);
            q = q << 16 | a / b, r = a % b;
        }
        return *rest = r, q;
    }
    if (n < d) return *rest = n, 0;
    int s = top_zeros(d) - top_zeros(n);
    if (s < 0) s = 0;
    for (d <<= s; s >= 0; s--, d >>= 1) {
        q <<= 1;
        if (n >= d) n -= d, q |= 1;
    }
    return *rest = n, q;
}

int64_t divide_signed(int64_t n, int64_t d, int64_t *rest) {
    uint64_t r, q = divide(n < 0 ? 0 - (uint64_t)n : (uint64_t)n, d < 0 ? 0 - (uint64_t)d : (uint64_t)d, &r);
    *rest = (int64_t)(n < 0 ? 0 - r : r);
    return (int64_t)((n < 0) != (d < 0) ? 0 - q : q);
}

// The answer goes in r0-r1 and the rest in r2-r3, which C cannot say.
#define PAIR(name, to) __asm__(".pushsection .text\n.arm\n.balign 4\n.global " name "\n.type " name ", %function\n" name \
    ":\n push {r11, lr}\n sub sp, sp, #16\n add r12, sp, #8\n str r12, [sp]\n bl " to "\n ldr r2, [sp, #8]\n ldr r3, [sp, #12]\n add sp, sp, #16\n pop {r11, pc}\n.popsection\n")
PAIR("__aeabi_uldivmod", "divide");
PAIR("__aeabi_ldivmod", "divide_signed");

#define BASE __attribute__((pcs("aapcs"))) // these take and give floats in ordinary registers
BASE float __aeabi_ul2f(uint64_t v) { return (float)((double)(uint32_t)(v >> 32) * 4294967296.0 + (double)(uint32_t)v); }
BASE float __aeabi_l2f(int64_t v) { return (float)((double)(int32_t)(v >> 32) * 4294967296.0 + (double)(uint32_t)v); }

void *memmove(void *, const void *, size_t); // in lib.c, with the rest
void __aeabi_memcpy(void *a, const void *b, size_t n) { memcpy(a, b, n); }
void __aeabi_memcpy4(void *a, const void *b, size_t n) { memcpy(a, b, n); }
void __aeabi_memcpy8(void *a, const void *b, size_t n) { memcpy(a, b, n); }
void __aeabi_memmove(void *a, const void *b, size_t n) { memmove(a, b, n); }
void __aeabi_memmove4(void *a, const void *b, size_t n) { memmove(a, b, n); }
void __aeabi_memmove8(void *a, const void *b, size_t n) { memmove(a, b, n); }
void __aeabi_memset(void *a, size_t n, int c) { memset(a, c, n); }
void __aeabi_memset4(void *a, size_t n, int c) { memset(a, c, n); }
void __aeabi_memset8(void *a, size_t n, int c) { memset(a, c, n); }
void __aeabi_memclr(void *a, size_t n) { memset(a, 0, n); }
void __aeabi_memclr4(void *a, size_t n) { memset(a, 0, n); }
void __aeabi_memclr8(void *a, size_t n) { memset(a, 0, n); }

#ifdef VIRT
void arith_check(void) {
    static volatile uint64_t v[] = {0, 1, 2, 9, 10, 0xffff, 0x10000, 0x10001, 1000000, 0x7fffffff, 0x80000000, 0xffffffff, 0x100000000, 0x123456789abcdef0, 0x7fffffffffffffff, 0x8000000000000000, 0xfffffffffffffffe, 0xffffffffffffffff};
    enum { N = sizeof v / sizeof *v };
    int bad = 0;
    for (int i = 0; i < N; i++) for (int k = 1; k < N; k++) {
        uint64_t a = v[i], b = v[k], q = a / b, r = a % b;
        bad += r >= b || q * b + r != a || (q && b > ~0ull / q);
        int64_t c = (int64_t)a, d = (int64_t)b;
        if (d == -1) continue;
        int64_t x = c / d, y = c % d;
        bad += (uint64_t)x * (uint64_t)d + (uint64_t)y != (uint64_t)c || (y && (y < 0) != (c < 0)) || (d > 0 ? y >= d || -y >= d : y <= d || -y <= d);
    }
    volatile uint64_t big = 0x100000000ull, three = 3000000000ull;
    volatile int64_t less = -5000000000ll;
    bad += (float)big != 4294967296.0f || (float)three != 3000000000.0f || (float)less != -5000000000.0f;
    static volatile uint8_t m[64];
    for (int off = 1; off < 9; off++) {
        for (int i = 0; i < 64; i++) m[i] = (uint8_t)i;
        memmove((uint8_t *)m + off, (uint8_t *)m + 1, 40);
        for (int i = 0; i < 40; i++) bad += m[off + i] != i + 1;
        bad += m[off + 40] != (off + 40);
        for (int i = 0; i < 64; i++) m[i] = (uint8_t)i;
        memmove((uint8_t *)m + 1, (uint8_t *)m + off, 40);
        for (int i = 0; i < 40; i++) bad += m[1 + i] != off + i;
    }
    klog("arithmetic: %d wrong", bad);
}
#endif
