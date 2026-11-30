#include "hash.h"
#include <stdint.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <limits.h>
#else
typedef struct {
    uint32_t h[8];
    unsigned char block[64];
    size_t used;
} Sha256;
static uint32_t rotr(uint32_t x, unsigned n) {
    return (x >> n) | (x << (32u - n));
}
static void transform(Sha256 *s, const unsigned char b[64]) {
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u,
        0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu,
        0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu,
        0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
        0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
        0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u,
        0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u,
        0xc67178f2u};
    uint32_t w[64], a, c, d, e, f, g, h, bb;
    for (size_t i = 0; i < 16; ++i)
        w[i] = (uint32_t)b[i * 4] << 24 | (uint32_t)b[i * 4 + 1] << 16 |
               (uint32_t)b[i * 4 + 2] << 8 | (uint32_t)b[i * 4 + 3];
    for (size_t i = 16; i < 64; ++i) {
        uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0];
    bb = s->h[1];
    c = s->h[2];
    d = s->h[3];
    e = s->h[4];
    f = s->h[5];
    g = s->h[6];
    h = s->h[7];
    for (size_t i = 0; i < 64; ++i) {
        uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + s1 + ch + k[i] + w[i];
        uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        uint32_t maj = (a & bb) ^ (a & c) ^ (bb & c);
        uint32_t t2 = s0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = bb;
        bb = a;
        a = t1 + t2;
    }
    s->h[0] += a;
    s->h[1] += bb;
    s->h[2] += c;
    s->h[3] += d;
    s->h[4] += e;
    s->h[5] += f;
    s->h[6] += g;
    s->h[7] += h;
}
static void update(Sha256 *s, const unsigned char *data, size_t n) {
    while (n) {
        size_t take = 64 - s->used;
        if (take > n)
            take = n;
        memcpy(s->block + s->used, data, take);
        s->used += take;
        data += take;
        n -= take;
        if (s->used == 64) {
            transform(s, s->block);
            s->used = 0;
        }
    }
}
#endif
int hash_sha256(const void *data, size_t length, char hex[65]) {
    static const char digits[] = "0123456789abcdef";
    unsigned char value[32];
    if (!hex || (!data && length) || length > UINT64_MAX / 8)
        return 0;
    hex[0] = 0;
#ifdef _WIN32
    /* Same BCrypt provider/create/update/finish flow as the existing order export. */
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    const unsigned char *p = (const unsigned char *)data;
    size_t remaining = length;
    int ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) >= 0 &&
             BCryptCreateHash(alg, &hash, NULL, 0, NULL, 0, 0) >= 0;
    while (ok && remaining) {
        ULONG n = remaining > ULONG_MAX ? ULONG_MAX : (ULONG)remaining;
        ok = BCryptHashData(hash, (PUCHAR)p, n, 0) >= 0;
        p += n;
        remaining -= n;
    }
    if (ok)
        ok = BCryptFinishHash(hash, value, sizeof value, 0) >= 0;
    if (hash)
        BCryptDestroyHash(hash);
    if (alg)
        BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok)
        return 0;
#else
    Sha256 s = {{0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au, 0x510e527fu, 0x9b05688cu,
                 0x1f83d9abu, 0x5be0cd19u},
                {0},
                0};
    uint64_t bits = (uint64_t)length * 8;
    unsigned char end[72] = {0x80};
    update(&s, (const unsigned char *)data, length);
    size_t padding = s.used < 56 ? 56 - s.used : 120 - s.used;
    for (size_t i = 0; i < 8; ++i)
        end[padding + i] = (unsigned char)(bits >> (56 - i * 8));
    update(&s, end, padding + 8);
    for (size_t i = 0; i < 8; ++i) {
        value[4 * i] = (unsigned char)(s.h[i] >> 24);
        value[4 * i + 1] = (unsigned char)(s.h[i] >> 16);
        value[4 * i + 2] = (unsigned char)(s.h[i] >> 8);
        value[4 * i + 3] = (unsigned char)s.h[i];
    }
#endif
    for (size_t i = 0; i < 32; ++i) {
        hex[2 * i] = digits[value[i] >> 4];
        hex[2 * i + 1] = digits[value[i] & 15];
    }
    hex[64] = 0;
    return 1;
}
