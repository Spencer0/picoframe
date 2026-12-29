// The maths behind a Wi-Fi password (WPA2): SHA-1, HMAC, PBKDF2, AES-128 and its key wrap.
#pragma once
#include <stdint.h>

void sha1(const void *data, uint32_t len, uint8_t out[20]);

typedef struct { uint32_t in[5], out[5]; } Hmac; // a key, prepared
void hmac_key(Hmac *h, const void *key, uint32_t len);
void hmac_sha1(const Hmac *h, const void *data, uint32_t len, uint8_t out[20]);
void prf(const uint8_t *key, uint32_t key_len, const char *label, const uint8_t *data, uint32_t len, uint8_t *out, uint32_t out_len);

// From password and network name to the 32-byte key both sides share. Slow on purpose
// (8192 rounds), so it is done in portions: call pass_step until it returns 1.
typedef struct { Hmac key; uint32_t u[5], t[5]; int block, round, name_len; uint8_t name[32], out[32]; } Pass;
void pass_begin(Pass *p, const char *password, const char *name);
int pass_step(Pass *p, int rounds);

void aes_wrap(const uint8_t key[16], const uint8_t *in, uint32_t len, uint8_t *out);  // out is 8 longer
int aes_unwrap(const uint8_t key[16], const uint8_t *in, uint32_t len, uint8_t *out); // out is 8 shorter; 0 if damaged
int equal(const void *a, const void *b, uint32_t n);
