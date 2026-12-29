// The few C library functions the compiler expects to exist.
#include <stddef.h>
#include <stdint.h>

void *memcpy(void *restrict d, const void *restrict s, size_t n) {
    uint8_t *a = d;
    const uint8_t *b = s;
    if (!(((uintptr_t)a ^ (uintptr_t)b) & 3)) {
        for (; n && ((uintptr_t)a & 3); n--) *a++ = *b++;
        for (; n >= 32; n -= 32, a += 32, b += 32) {
            uint32_t *x = (uint32_t *)a;
            const uint32_t *y = (const uint32_t *)b;
            uint32_t p = y[0], q = y[1], r = y[2], t = y[3];
            x[0] = p, x[1] = q, x[2] = r, x[3] = t;
            p = y[4], q = y[5], r = y[6], t = y[7];
            x[4] = p, x[5] = q, x[6] = r, x[7] = t;
        }
    }
    while (n--) *a++ = *b++;
    return d;
}

void *memmove(void *d, const void *s, size_t n) {
    uint8_t *a = d;
    const uint8_t *b = s;
    if (a <= b || a >= b + n) return memcpy(d, s, n);
    while (n--) a[n] = b[n];
    return d;
}

void *memset(void *d, int c, size_t n) {
    uint8_t *a = d;
    for (; n && ((uintptr_t)a & 3); n--) *a++ = (uint8_t)c;
    uint32_t v = (uint8_t)c * 0x01010101u;
    for (; n >= 4; n -= 4, a += 4) *(uint32_t *)a = v;
    while (n--) *a++ = (uint8_t)c;
    return d;
}

int memcmp(const void *x, const void *y, size_t n) {
    const uint8_t *a = x, *b = y;
    for (; n; n--, a++, b++) if (*a != *b) return *a - *b;
    return 0;
}

size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

float sqrtf(float x) {
    __asm__("vsqrt.f32 %0, %0" : "+t"(x));
    return x;
}
