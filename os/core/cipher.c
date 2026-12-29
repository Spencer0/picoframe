#include "cipher.h"
#include "crypto.h"

#define memcpy __builtin_memcpy
#define memset __builtin_memset

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void to32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v; }
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void from32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }

// ---- hashes: FIPS 180-4 --------------------------------------------------

static const uint64_t K[80] = {
    0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc,
    0x3956c25bf348b538, 0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118,
    0xd807aa98a3030242, 0x12835b0145706fbe, 0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2,
    0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235, 0xc19bf174cf692694,
    0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65,
    0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5,
    0x983e5152ee66dfab, 0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4,
    0xc6e00bf33da88fc2, 0xd5a79147930aa725, 0x06ca6351e003826f, 0x142929670a0e6e70,
    0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed, 0x53380d139d95b3df,
    0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
    0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30,
    0xd192e819d6ef5218, 0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8,
    0x19a4c116b8d2d0c8, 0x1e376c085141ab53, 0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8,
    0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373, 0x682e6ff3d6b2b8a3,
    0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
    0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b,
    0xca273eceea26619c, 0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178,
    0x06f067aa72176fba, 0x0a637dc5a2c898a6, 0x113f9804bef90dae, 0x1b710b35131c471b,
    0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc, 0x431d67c49c100d4c,
    0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817,
};
#define ROR(x, n) ((x) >> (n) | (x) << (sizeof(x) * 8 - (n)))

static void block256(uint32_t *h, const uint8_t *p) {
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++) w[i] = be32(p + 4 * i);
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(v, h, 32);
    for (int i = 0; i < 64; i++) {
        uint32_t a = v[0], e = v[4];
        uint32_t x = v[7] + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & v[5]) ^ (~e & v[6])) + (uint32_t)(K[i] >> 32) + w[i];
        uint32_t y = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]));
        for (int k = 7; k; k--) v[k] = v[k - 1];
        v[4] += x, v[0] = x + y;
    }
    for (int i = 0; i < 8; i++) h[i] += v[i];
}

void sha256_begin(Sha256 *s) {
    static const uint32_t start[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, start, 32);
    s->n = 0;
}

void sha256_add(Sha256 *s, const void *data, uint32_t n) {
    const uint8_t *p = data;
    while (n) {
        uint32_t at = s->n & 63, k = 64 - at < n ? 64 - at : n;
        memcpy(s->b + at, p, k);
        s->n += k, p += k, n -= k;
        if (!(s->n & 63)) block256(s->h, s->b);
    }
}

void sha256_end(Sha256 *s, uint8_t out[32]) {
    static const uint8_t pad[64] = {0x80};
    uint64_t bits = s->n * 8;
    uint8_t len[8];
    to32(len, (uint32_t)(bits >> 32)), to32(len + 4, (uint32_t)bits);
    sha256_add(s, pad, 1 + (55 - s->n) % 64);
    sha256_add(s, len, 8);
    for (int i = 0; i < 8; i++) to32(out + 4 * i, s->h[i]);
}

void sha256(const void *p, uint32_t n, uint8_t out[32]) {
    Sha256 s;
    sha256_begin(&s), sha256_add(&s, p, n), sha256_end(&s, out);
}

static void block512(uint64_t *h, const uint8_t *p) {
    uint64_t w[80], v[8];
    for (int i = 0; i < 16; i++) w[i] = (uint64_t)be32(p + 8 * i) << 32 | be32(p + 8 * i + 4);
    for (int i = 16; i < 80; i++)
        w[i] = w[i - 16] + (ROR(w[i - 15], 1) ^ ROR(w[i - 15], 8) ^ w[i - 15] >> 7) + w[i - 7] + (ROR(w[i - 2], 19) ^ ROR(w[i - 2], 61) ^ w[i - 2] >> 6);
    memcpy(v, h, 64);
    for (int i = 0; i < 80; i++) {
        uint64_t a = v[0], e = v[4];
        uint64_t x = v[7] + (ROR(e, 14) ^ ROR(e, 18) ^ ROR(e, 41)) + ((e & v[5]) ^ (~e & v[6])) + K[i] + w[i];
        uint64_t y = (ROR(a, 28) ^ ROR(a, 34) ^ ROR(a, 39)) + ((a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]));
        for (int k = 7; k; k--) v[k] = v[k - 1];
        v[4] += x, v[0] = x + y;
    }
    for (int i = 0; i < 8; i++) h[i] += v[i];
}

static void sha_long(uint64_t *h, const void *data, uint32_t n, uint8_t *out, int words) {
    const uint8_t *p = data;
    uint8_t last[256] = {0};
    uint32_t left = n;
    for (; left >= 128; left -= 128, p += 128) block512(h, p);
    uint32_t size = left < 112 ? 128 : 256;
    memcpy(last, p, left);
    last[left] = 0x80;
    to32(last + size - 4, n << 3), last[size - 5] = (uint8_t)(n >> 29);
    for (uint32_t i = 0; i < size; i += 128) block512(h, last + i);
    for (int i = 0; i < words; i++) to32(out + 8 * i, (uint32_t)(h[i] >> 32)), to32(out + 8 * i + 4, (uint32_t)h[i]);
}

void sha384(const void *p, uint32_t n, uint8_t out[48]) {
    uint64_t h[8] = {0xcbbb9d5dc1059ed8, 0x629a292a367cd507, 0x9159015a3070dd17, 0x152fecd8f70e5939,
                     0x67332667ffc00b31, 0x8eb44a8768581511, 0xdb0c2e0d64f98fa7, 0x47b5481dbefa4fa4};
    sha_long(h, p, n, out, 6);
}

void sha512(const void *p, uint32_t n, uint8_t out[64]) {
    uint64_t h[8] = {0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1,
                     0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179};
    sha_long(h, p, n, out, 8);
}

void hmac_sha256(const uint8_t *key, uint32_t key_len, const void *p, uint32_t n, uint8_t out[32]) {
    uint8_t k[64] = {0};
    Sha256 s;
    if (key_len > 64) sha256(key, key_len, k);
    else memcpy(k, key, key_len);
    for (int i = 0; i < 64; i++) k[i] ^= 0x36;
    sha256_begin(&s), sha256_add(&s, k, 64), sha256_add(&s, p, n), sha256_end(&s, out);
    for (int i = 0; i < 64; i++) k[i] ^= 0x36 ^ 0x5c;
    sha256_begin(&s), sha256_add(&s, k, 64), sha256_add(&s, out, 32), sha256_end(&s, out);
}

// ---- ChaCha20-Poly1305: RFC 8439 -----------------------------------------

static void chacha(const uint32_t in[16], uint32_t x[16]) {
    memcpy(x, in, 64);
    #define ROL(v, n) ((v) << (n) | (v) >> (32 - (n)))
    #define QUARTER(a, b, c, d) (x[a] += x[b], x[d] = ROL(x[d] ^ x[a], 16), x[c] += x[d], x[b] = ROL(x[b] ^ x[c], 12), \
                                 x[a] += x[b], x[d] = ROL(x[d] ^ x[a], 8), x[c] += x[d], x[b] = ROL(x[b] ^ x[c], 7))
    for (int i = 0; i < 10; i++) {
        QUARTER(0, 4, 8, 12), QUARTER(1, 5, 9, 13), QUARTER(2, 6, 10, 14), QUARTER(3, 7, 11, 15);
        QUARTER(0, 5, 10, 15), QUARTER(1, 6, 11, 12), QUARTER(2, 7, 8, 13), QUARTER(3, 4, 9, 14);
    }
    for (int i = 0; i < 16; i++) x[i] += in[i];
}

typedef struct { uint32_t r[5], h[5], pad[4]; } Poly;

static void poly_blocks(Poly *s, const uint8_t *p, uint32_t n) { // the last one filled up with zeros
    const uint32_t *r = s->r;
    uint32_t *h = s->h;
    for (; n; p += 16) {
        uint8_t last[16] = {0};
        const uint8_t *q = p;
        if (n < 16) memcpy(last, p, n), q = last, n = 16;
        n -= 16;
        h[0] += le32(q) & 0x3ffffff, h[1] += le32(q + 3) >> 2 & 0x3ffffff, h[2] += le32(q + 6) >> 4 & 0x3ffffff;
        h[3] += le32(q + 9) >> 6, h[4] += le32(q + 12) >> 8 | 1 << 24;
        uint64_t d[5], c = 0;
        for (int i = 0; i < 5; i++) {
            d[i] = 0;
            for (int j = 0; j < 5; j++) d[i] += (uint64_t)h[j] * (j <= i ? r[i - j] : 5 * r[5 + i - j]);
        }
        for (int i = 0; i < 5; i++) d[i] += c, h[i] = (uint32_t)d[i] & 0x3ffffff, c = d[i] >> 26;
        h[0] += (uint32_t)c * 5, h[1] += h[0] >> 26, h[0] &= 0x3ffffff;
    }
}

static void poly_end(Poly *s, uint8_t tag[16]) {
    uint32_t *h = s->h, g[5], c = 0;
    for (int k = 0; k < 2; k++) {
        for (int i = 0; i < 5; i++) h[i] += c, c = h[i] >> 26, h[i] &= 0x3ffffff;
        c *= 5;
    }
    h[0] += c;
    c = 5;
    for (int i = 0; i < 5; i++) g[i] = h[i] + c, c = g[i] >> 26, g[i] &= 0x3ffffff;
    uint32_t over = 0 - c; // all ones if h was 2^130 - 5 or more
    for (int i = 0; i < 5; i++) h[i] = (h[i] & ~over) | (g[i] & over);
    uint32_t w[4] = {h[0] | h[1] << 26, h[1] >> 6 | h[2] << 20, h[2] >> 12 | h[3] << 14, h[3] >> 18 | h[4] << 8};
    uint64_t t = 0;
    for (int i = 0; i < 4; i++) t += (uint64_t)w[i] + s->pad[i], from32(tag + 4 * i, (uint32_t)t), t >>= 32;
}

static void cipher(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *more, uint32_t more_n, uint8_t *p, uint32_t n, uint8_t tag[16], int opening) {
    uint32_t in[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574}, x[16];
    for (int i = 0; i < 8; i++) in[4 + i] = le32(key + 4 * i);
    for (int i = 0; i < 3; i++) in[13 + i] = le32(nonce + 4 * i);
    chacha(in, x);
    Poly s = {{x[0] & 0x3ffffff, (x[0] >> 26 | x[1] << 6) & 0x3ffff03, (x[1] >> 20 | x[2] << 12) & 0x3ffc0ff, (x[2] >> 14 | x[3] << 18) & 0x3f03fff, x[3] >> 8 & 0xfffff},
              {0}, {x[4], x[5], x[6], x[7]}};
    uint8_t sizes[16] = {0};
    poly_blocks(&s, more, more_n);
    if (opening) poly_blocks(&s, p, n);
    for (uint32_t at = 0; at < n; at += 64) {
        in[12]++;
        chacha(in, x);
        uint32_t k = n - at < 64 ? n - at : 64;
        for (uint32_t i = 0; i < k; i++) p[at + i] ^= (uint8_t)(x[i / 4] >> i % 4 * 8);
    }
    if (!opening) poly_blocks(&s, p, n);
    from32(sizes, more_n), from32(sizes + 8, n);
    poly_blocks(&s, sizes, 16);
    poly_end(&s, tag);
}

void seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *more, uint32_t more_n, uint8_t *p, uint32_t n, uint8_t tag[16]) {
    cipher(key, nonce, more, more_n, p, n, tag, 0);
}

int unseal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *more, uint32_t more_n, uint8_t *p, uint32_t n, const uint8_t tag[16]) {
    uint8_t t[16];
    cipher(key, nonce, more, more_n, p, n, t, 1);
    return equal(t, tag, 16);
}

// ---- X25519: RFC 7748, a common secret -----------------------------------
// Numbers modulo 2^255 - 19 as ten pieces of 26 and 25 bits. Takes equally long whatever the secret.

typedef int32_t Fe[10];

static void fe_carry(Fe r, int64_t *t) {
    for (int round = 0; round < 2; round++) for (int i = 0; i < 10; i++) {
        int bits = i & 1 ? 25 : 26;
        int64_t c = (t[i] + (1 << (bits - 1))) >> bits;
        t[i] -= c * (1 << bits);
        if (i < 9) t[i + 1] += c;
        else t[0] += 19 * c;
    }
    for (int i = 0; i < 10; i++) r[i] = (int32_t)t[i];
}

static void fe_mul(Fe r, const Fe a, const Fe b) {
    int64_t t[10];
    for (int i = 0; i < 10; i++) {
        int64_t v = 0;
        for (int j = 0; j < 10; j++) {
            int k = (i - j + 10) % 10;
            int64_t m = (int64_t)a[j] * b[k];
            if (j & k & 1) m *= 2;
            if (j > i) m *= 19;
            v += m;
        }
        t[i] = v;
    }
    fe_carry(r, t);
}

static void fe_mix(Fe r, const Fe a, const Fe b, int sign) { for (int i = 0; i < 10; i++) r[i] = a[i] + sign * b[i]; }

static void fe_swap(Fe a, Fe b, uint32_t yes) {
    for (int i = 0; i < 10; i++) {
        int32_t d = (a[i] ^ b[i]) & (int32_t)(0 - yes);
        a[i] ^= d, b[i] ^= d;
    }
}

void x25519(uint8_t out[32], const uint8_t secret[32], const uint8_t *point) {
    static const uint8_t nine[32] = {9};
    static const uint8_t at[10] = {0, 26, 51, 77, 102, 128, 153, 179, 204, 230};
    uint8_t e[32], u[33];
    Fe x1, x2 = {1}, z2 = {0}, x3, z3 = {1}, a, b, c, d, aa, bb;
    memcpy(e, secret, 32), memcpy(u, point ? point : nine, 32);
    e[0] &= 248, e[31] = (e[31] & 127) | 64, u[31] &= 127, u[32] = 0;
    for (int i = 0; i < 10; i++) {
        uint64_t v = 0;
        for (int k = 4; k >= 0; k--) v = v << 8 | (at[i] / 8 + k < 33 ? u[at[i] / 8 + k] : 0);
        x1[i] = (int32_t)(v >> at[i] % 8 & (i & 1 ? 0x1ffffff : 0x3ffffff));
    }
    memcpy(x3, x1, sizeof x1);
    uint32_t swapped = 0;
    for (int i = 254; i >= 0; i--) {
        uint32_t bit = e[i / 8] >> i % 8 & 1;
        fe_swap(x2, x3, swapped ^ bit), fe_swap(z2, z3, swapped ^ bit);
        swapped = bit;
        fe_mix(a, x2, z2, 1), fe_mix(b, x2, z2, -1), fe_mix(c, x3, z3, 1), fe_mix(d, x3, z3, -1);
        fe_mul(d, d, a), fe_mul(c, c, b);
        fe_mul(aa, a, a), fe_mul(bb, b, b);
        fe_mix(x3, d, c, 1), fe_mix(z3, d, c, -1);
        fe_mul(x3, x3, x3), fe_mul(z3, z3, z3), fe_mul(z3, z3, x1);
        fe_mul(x2, aa, bb);
        fe_mix(a, aa, bb, -1);
        int64_t t[10];
        for (int k = 0; k < 10; k++) t[k] = (int64_t)a[k] * 121665;
        fe_carry(b, t);
        fe_mix(b, b, aa, 1);
        fe_mul(z2, a, b);
    }
    fe_swap(x2, x3, swapped), fe_swap(z2, z3, swapped);
    // z2 to the power p - 2 is one divided by z2: all bits set but 2 and 4
    Fe inv = {1};
    for (int i = 254; i >= 0; i--) {
        fe_mul(inv, inv, inv);
        if (i != 2 && i != 4) fe_mul(inv, inv, z2);
    }
    fe_mul(x2, x2, inv);
    int64_t v[10], q;
    for (int i = 0; i < 10; i++) v[i] = x2[i];
    for (int round = 0; round < 3; round++) for (int i = 0; i < 10; i++) { // all pieces positive
        int bits = i & 1 ? 25 : 26;
        q = v[i] >> bits;
        v[i] -= q * (1 << bits);
        if (i < 9) v[i + 1] += q;
        else v[0] += 19 * q;
    }
    q = (v[0] + 19) >> 26; // p or more left?
    for (int i = 1; i < 10; i++) q = (v[i] + q) >> (i & 1 ? 25 : 26);
    v[0] += 19 * q;
    for (int i = 0; i < 9; i++) v[i + 1] += v[i] >> (i & 1 ? 25 : 26), v[i] &= i & 1 ? 0x1ffffff : 0x3ffffff;
    v[9] &= 0x1ffffff;
    memset(out, 0, 32);
    for (int i = 0; i < 10; i++) for (int k = 0; k < 4 + 1; k++) if (at[i] / 8 + k < 32) out[at[i] / 8 + k] |= (uint8_t)(((uint64_t)v[i] << at[i] % 8) >> 8 * k);
}

// ---- signatures: FIPS 186-4, P-256 and P-384 ------------------------------
// Only checking, so nothing secret here. Numbers are little-endian words, in Montgomery form.

enum { MOST = 12, LONG = 128 }; // words in a number: on a curve, and with RSA
typedef struct { uint32_t p[MOST], n[MOST], b[MOST], x[MOST], y[MOST]; } Curve;
static const Curve curves[2] = {
    {{0xffffffff, 0xffffffff, 0xffffffff, 0x00000000, 0x00000000, 0x00000000, 0x00000001, 0xffffffff},
     {0xfc632551, 0xf3b9cac2, 0xa7179e84, 0xbce6faad, 0xffffffff, 0xffffffff, 0x00000000, 0xffffffff},
     {0x27d2604b, 0x3bce3c3e, 0xcc53b0f6, 0x651d06b0, 0x769886bc, 0xb3ebbd55, 0xaa3a93e7, 0x5ac635d8},
     {0xd898c296, 0xf4a13945, 0x2deb33a0, 0x77037d81, 0x63a440f2, 0xf8bce6e5, 0xe12c4247, 0x6b17d1f2},
     {0x37bf51f5, 0xcbb64068, 0x6b315ece, 0x2bce3357, 0x7c0f9e16, 0x8ee7eb4a, 0xfe1a7f9b, 0x4fe342e2}},
    {{0xffffffff, 0x00000000, 0x00000000, 0xffffffff, 0xfffffffe, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff},
     {0xccc52973, 0xecec196a, 0x48b0a77a, 0x581a0db2, 0xf4372ddf, 0xc7634d81, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff},
     {0xd3ec2aef, 0x2a85c8ed, 0x8a2ed19d, 0xc656398d, 0x5013875a, 0x0314088f, 0xfe814112, 0x181d9c6e, 0xe3f82d19, 0x988e056b, 0xe23ee7e4, 0xb3312fa7},
     {0x72760ab7, 0x3a545e38, 0xbf55296c, 0x5502f25d, 0x82542a38, 0x59f741e0, 0x8ba79b98, 0x6e1d3b62, 0xf320ad74, 0x8eb1c71e, 0xbe8b0537, 0xaa87ca22},
     {0x90ea0e5f, 0x7a431d7c, 0x1d7e819d, 0x0a60b1ce, 0xb5f0b8c0, 0xe9da3113, 0x289a147c, 0xf8f41dbd, 0x9292dc29, 0x5d9e98bf, 0x96262c6f, 0x3617de4a}},
};

typedef struct { const uint32_t *m; uint32_t inv, square[LONG]; int n; } Mod; // square: to bring a number into Montgomery form

static int less(const uint32_t *a, const uint32_t *b, int n) {
    while (n--) if (a[n] != b[n]) return a[n] < b[n];
    return 0;
}

static uint32_t minus(uint32_t *r, const uint32_t *a, const uint32_t *b, int n) {
    int64_t c = 0;
    for (int i = 0; i < n; i++) c += (int64_t)a[i] - b[i], r[i] = (uint32_t)c, c >>= 32;
    return (uint32_t)c & 1;
}

static void add_mod(uint32_t *r, const uint32_t *a, const uint32_t *b, const Mod *m) {
    uint64_t c = 0;
    for (int i = 0; i < m->n; i++) c += (uint64_t)a[i] + b[i], r[i] = (uint32_t)c, c >>= 32;
    if (c || !less(r, m->m, m->n)) minus(r, r, m->m, m->n);
}

static void sub_mod(uint32_t *r, const uint32_t *a, const uint32_t *b, const Mod *m) {
    if (!minus(r, a, b, m->n)) return;
    uint64_t c = 0;
    for (int i = 0; i < m->n; i++) c += (uint64_t)r[i] + m->m[i], r[i] = (uint32_t)c, c >>= 32;
}

static void mul_mod(uint32_t *r, const uint32_t *a, const uint32_t *b, const Mod *m) {
    uint32_t t[LONG + 2];
    int n = m->n;
    memset(t, 0, (uint32_t)(n + 2) * 4);
    for (int i = 0; i < n; i++) {
        uint64_t c = 0;
        for (int j = 0; j < n; j++) c += (uint64_t)a[j] * b[i] + t[j], t[j] = (uint32_t)c, c >>= 32;
        c += t[n], t[n] = (uint32_t)c, t[n + 1] = (uint32_t)(c >> 32);
        uint32_t q = t[0] * m->inv;
        c = (uint64_t)q * m->m[0] + t[0], c >>= 32;
        for (int j = 1; j < n; j++) c += (uint64_t)q * m->m[j] + t[j], t[j - 1] = (uint32_t)c, c >>= 32;
        c += t[n], t[n - 1] = (uint32_t)c;
        t[n] = t[n + 1] + (uint32_t)(c >> 32);
    }
    if (t[n] || !less(t, m->m, n)) minus(r, t, m->m, n);
    else memcpy(r, t, (uint32_t)n * 4);
}

static void mod_begin(Mod *m, const uint32_t *p, int n) {
    uint32_t inv = 1;
    for (int i = 0; i < 5; i++) inv *= 2 - p[0] * inv;
    m->m = p, m->n = n, m->inv = 0 - inv;
    memset(m->square, 0, sizeof m->square);
    m->square[0] = 1;
    for (int i = 0; i < 64 * n; i++) add_mod(m->square, m->square, m->square, m);
}

typedef struct { uint32_t x[MOST], y[MOST], z[MOST]; } Point; // z 0: nowhere

static int zero(const uint32_t *a, int n) {
    uint32_t v = 0;
    while (n--) v |= a[n];
    return !v;
}

static void twice(Point *p, const Mod *m) {
    uint32_t d[MOST], g[MOST], b[MOST], a[MOST], t[MOST];
    if (zero(p->z, m->n)) return;
    mul_mod(d, p->z, p->z, m), mul_mod(g, p->y, p->y, m), mul_mod(b, p->x, g, m);
    sub_mod(a, p->x, d, m), add_mod(t, p->x, d, m), mul_mod(a, a, t, m), add_mod(t, a, a, m), add_mod(a, a, t, m);
    add_mod(t, p->y, p->z, m), mul_mod(t, t, t, m), sub_mod(t, t, g, m), sub_mod(p->z, t, d, m);
    add_mod(b, b, b, m), add_mod(b, b, b, m);
    mul_mod(p->x, a, a, m), sub_mod(p->x, p->x, b, m), sub_mod(p->x, p->x, b, m);
    sub_mod(b, b, p->x, m), mul_mod(b, b, a, m);
    mul_mod(g, g, g, m), add_mod(g, g, g, m), add_mod(g, g, g, m), add_mod(g, g, g, m);
    sub_mod(p->y, b, g, m);
}

static void plus(Point *p, const Point *q, const Mod *m) {
    uint32_t zz[MOST], ww[MOST], u[MOST], v[MOST], s[MOST], t[MOST], h[MOST], r[MOST], hh[MOST];
    if (zero(q->z, m->n)) return;
    if (zero(p->z, m->n)) { *p = *q; return; }
    mul_mod(zz, p->z, p->z, m), mul_mod(ww, q->z, q->z, m);
    mul_mod(u, p->x, ww, m), mul_mod(v, q->x, zz, m);
    mul_mod(s, p->y, q->z, m), mul_mod(s, s, ww, m), mul_mod(t, q->y, p->z, m), mul_mod(t, t, zz, m);
    sub_mod(h, v, u, m), sub_mod(r, t, s, m);
    if (zero(h, m->n)) {
        if (zero(r, m->n)) twice(p, m);
        else memset(p->z, 0, sizeof p->z);
        return;
    }
    mul_mod(p->z, p->z, q->z, m), mul_mod(p->z, p->z, h, m);
    mul_mod(hh, h, h, m), mul_mod(h, hh, h, m), mul_mod(u, u, hh, m);
    mul_mod(p->x, r, r, m), sub_mod(p->x, p->x, h, m), sub_mod(p->x, p->x, u, m), sub_mod(p->x, p->x, u, m);
    sub_mod(u, u, p->x, m), mul_mod(u, u, r, m), mul_mod(s, s, h, m), sub_mod(p->y, u, s, m);
}

static void read_number(uint32_t *r, const uint8_t *p, int n) { for (int i = 0; i < n; i++) r[i] = be32(p + 4 * (n - 1 - i)); }

int signed_by(int size, const uint8_t *key, const uint8_t *hash, int hash_n, const uint8_t *r8, const uint8_t *s8) {
    const Curve *c = &curves[size == 48];
    int n = size / 4;
    Mod p, q;
    uint32_t r[MOST], s[MOST], e[MOST], w[MOST], a[MOST], b[MOST], t[MOST], one[MOST] = {1};
    Point sums[4], at;
    uint8_t h[48] = {0};
    memcpy(h + (hash_n < size ? size - hash_n : 0), hash, (uint32_t)(hash_n < size ? hash_n : size)); // too long: its first part counts
    read_number(r, r8, n), read_number(s, s8, n), read_number(e, h, n);
    if (zero(r, n) || zero(s, n) || !less(r, c->n, n) || !less(s, c->n, n)) return 0;
    mod_begin(&p, c->p, n), mod_begin(&q, c->n, n);
    Point *G = &sums[1], *Q = &sums[2];
    memset(sums, 0, sizeof sums);
    read_number(Q->x, key, n), read_number(Q->y, key + size, n);
    if (!less(Q->x, c->p, n) || !less(Q->y, c->p, n)) return 0;
    mul_mod(Q->x, Q->x, p.square, &p), mul_mod(Q->y, Q->y, p.square, &p), mul_mod(Q->z, one, p.square, &p);
    mul_mod(G->x, c->x, p.square, &p), mul_mod(G->y, c->y, p.square, &p), memcpy(G->z, Q->z, sizeof G->z);
    // on the curve? y^2 = x^3 - 3x + b
    mul_mod(t, Q->x, Q->x, &p);
    for (int i = 0; i < 3; i++) sub_mod(t, t, Q->z, &p);
    mul_mod(t, t, Q->x, &p), mul_mod(a, c->b, p.square, &p), add_mod(t, t, a, &p), mul_mod(b, Q->y, Q->y, &p);
    sub_mod(t, t, b, &p);
    if (!zero(t, n)) return 0;
    sums[3] = *G, plus(&sums[3], Q, &p);
    // w = 1 / s, then point = e w G + r w Q
    if (!less(e, c->n, n)) minus(e, e, c->n, n);
    uint32_t two[MOST] = {2}, power[MOST];
    minus(power, c->n, two, n);
    mul_mod(s, s, q.square, &q), mul_mod(w, one, q.square, &q);
    for (int i = 32 * n - 1; i >= 0; i--) {
        mul_mod(w, w, w, &q);
        if (power[i / 32] >> i % 32 & 1) mul_mod(w, w, s, &q);
    }
    mul_mod(a, e, w, &q), mul_mod(b, r, w, &q);
    memset(&at, 0, sizeof at);
    for (int i = 32 * n - 1; i >= 0; i--) {
        twice(&at, &p);
        plus(&at, &sums[(a[i / 32] >> i % 32 & 1) | (b[i / 32] >> i % 32 & 1) << 1], &p);
    }
    if (zero(at.z, n)) return 0;
    mul_mod(w, at.z, at.z, &p); // its x is r, or r + n if that still fits
    for (int k = 0; k < 2; k++) {
        mul_mod(t, r, p.square, &p), mul_mod(t, t, w, &p), sub_mod(t, t, at.x, &p);
        if (zero(t, n)) return 1;
        uint64_t sum = 0;
        for (int i = 0; i < n; i++) sum += (uint64_t)r[i] + c->n[i], r[i] = (uint32_t)sum, sum >>= 32;
        if (sum || !less(r, c->p, n)) return 0;
    }
    return 0;
}

// ---- RSA: RFC 8017, only checking ----------------------------------------

static void hash_of(int hash_n, const void *p, uint32_t n, uint8_t *out) {
    if (hash_n == 32) sha256(p, n, out);
    else if (hash_n == 48) sha384(p, n, out);
    else sha512(p, n, out);
}

int signed_rsa(int size, const uint8_t *key, const uint8_t *hash, int hash_n, int pss, const uint8_t *sig, int sig_n) {
    static uint32_t m[LONG], v[LONG], r[LONG], one[LONG] = {1};
    static Mod mod;
    static uint8_t b[LONG * 4];
    int n = size / 4;
    if (size < 256 || size > LONG * 4 || size & 3 || sig_n != size || !(key[size - 1] & 1) || !(key[0] & 0x80)) return 0;
    read_number(m, key, n), read_number(v, sig, n);
    if (!less(v, m, n)) return 0;
    mod_begin(&mod, m, n);
    mul_mod(v, v, mod.square, &mod);
    memcpy(r, v, sizeof r);
    for (int i = 0; i < 16; i++) mul_mod(r, r, r, &mod); // to the power 65537
    mul_mod(r, r, v, &mod), mul_mod(r, r, one, &mod);
    for (int i = 0; i < n; i++) to32(b + 4 * i, r[n - 1 - i]);
    if (!pss) { // 0 1 255 ... 255 0, which hash, the hash
        uint8_t kind[19] = {0x30, (uint8_t)(17 + hash_n), 0x30, 13, 6, 9, 0x60, 0x86, 0x48, 1, 0x65, 3, 4, 2, (uint8_t)(hash_n == 32 ? 1 : hash_n == 48 ? 2 : 3), 5, 0, 4, (uint8_t)hash_n};
        int at = size - hash_n - 19;
        if (b[0] || b[1] != 1 || b[at - 1]) return 0;
        for (int i = 2; i < at - 1; i++) if (b[i] != 255) return 0;
        return equal(b + at, kind, 19) && equal(b + at + 19, hash, (uint32_t)hash_n);
    }
    uint8_t *h = b + size - hash_n - 1, again[8 + 64 + 64] = {0}, mask[64], in[68];
    int len = size - hash_n - 1, salt = len - hash_n;
    if (b[size - 1] != 0xbc || b[0] & 0x80) return 0; // our moduli always fill their first bit
    memcpy(in, h, (uint32_t)hash_n);
    for (int i = 0; i < len; i++) {
        if (i % hash_n == 0) to32(in + hash_n, (uint32_t)(i / hash_n)), hash_of(hash_n, in, (uint32_t)hash_n + 4, mask);
        b[i] ^= mask[i % hash_n];
    }
    b[0] &= 0x7f;
    for (int i = 0; i < salt - 1; i++) if (b[i]) return 0;
    if (b[salt - 1] != 1) return 0;
    memcpy(again + 8, hash, (uint32_t)hash_n), memcpy(again + 8 + hash_n, b + salt, (uint32_t)hash_n);
    hash_of(hash_n, again, 8 + 2 * (uint32_t)hash_n, mask);
    return equal(mask, h, (uint32_t)hash_n);
}
