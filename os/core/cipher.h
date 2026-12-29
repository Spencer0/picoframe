// What a secure connection is made of: hashes, the ChaCha20-Poly1305 cipher and the two kinds of curves.
#pragma once
#include <stdint.h>

typedef struct { uint32_t h[8]; uint64_t n; uint8_t b[64]; } Sha256;
void sha256_begin(Sha256 *s);
void sha256_add(Sha256 *s, const void *p, uint32_t n);
void sha256_end(Sha256 *s, uint8_t out[32]); // s can go on after a copy was ended
void sha256(const void *p, uint32_t n, uint8_t out[32]);
void sha384(const void *p, uint32_t n, uint8_t out[48]);
void hmac_sha256(const uint8_t *key, uint32_t key_len, const void *p, uint32_t n, uint8_t out[32]);

// In place. tag goes with the data; more is covered by it too, but stays readable.
void seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *more, uint32_t more_n, uint8_t *p, uint32_t n, uint8_t tag[16]);
int unseal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *more, uint32_t more_n, uint8_t *p, uint32_t n, const uint8_t tag[16]);

void x25519(uint8_t out[32], const uint8_t secret[32], const uint8_t point[32]); // point 0: the starting point

// Is this signature (r and s, size bytes each) over this hash made with this key (x and y)? size 32: P-256, 48: P-384
// The same with RSA. key: the modulus, size bytes; the exponent is always 65537. pss: the newer way to fill up the hash.
int signed_rsa(int size, const uint8_t *key, const uint8_t *hash, int hash_n, int pss, const uint8_t *sig, int sig_n);
void sha512(const void *p, uint32_t n, uint8_t out[64]);
int signed_by(int size, const uint8_t *key, const uint8_t *hash, int hash_n, const uint8_t *r, const uint8_t *s);
