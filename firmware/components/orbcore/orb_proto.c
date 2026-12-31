#include "orb_proto.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// ---------------- SHA-256 (FIPS 180-4), small and portable ----------------
static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void blk(orb_sha256_t *c, const uint8_t *p) {
    uint32_t w[64], a, b, cc, d, e, f, g, h;
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = c->s[0]; b = c->s[1]; cc = c->s[2]; d = c->s[3]; e = c->s[4]; f = c->s[5]; g = c->s[6]; h = c->s[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & cc) ^ (b & cc));
        h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->s[0] += a; c->s[1] += b; c->s[2] += cc; c->s[3] += d; c->s[4] += e; c->s[5] += f; c->s[6] += g; c->s[7] += h;
}
void orb_sha256_init(orb_sha256_t *c) {
    static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(c->s, iv, sizeof iv); c->n = 0; c->bl = 0;
}
void orb_sha256_update(orb_sha256_t *c, const void *d, size_t n) {
    const uint8_t *p = d; c->n += n;
    while (n) {
        size_t k = 64 - c->bl; if (k > n) k = n;
        memcpy(c->buf + c->bl, p, k); c->bl += k; p += k; n -= k;
        if (c->bl == 64) { blk(c, c->buf); c->bl = 0; }
    }
}
void orb_sha256_final(orb_sha256_t *c, uint8_t out[32]) {
    uint64_t bits = c->n * 8; uint8_t pad = 0x80;
    orb_sha256_update(c, &pad, 1); pad = 0;
    while (c->bl != 56) orb_sha256_update(c, &pad, 1);
    uint8_t L[8]; for (int i = 0; i < 8; i++) L[i] = (uint8_t)(bits >> (56 - 8 * i));
    orb_sha256_update(c, L, 8);
    for (int i = 0; i < 8; i++) { out[i * 4] = c->s[i] >> 24; out[i * 4 + 1] = c->s[i] >> 16; out[i * 4 + 2] = c->s[i] >> 8; out[i * 4 + 3] = c->s[i]; }
}
void orb_hmac_sha256(const uint8_t *key, size_t kl, const void *msg, size_t ml, uint8_t out[32]) {
    uint8_t k[64] = {0}, ip[64], op[64], ih[32]; orb_sha256_t c;
    if (kl > 64) { orb_sha256_init(&c); orb_sha256_update(&c, key, kl); orb_sha256_final(&c, k); } else memcpy(k, key, kl);
    for (int i = 0; i < 64; i++) { ip[i] = k[i] ^ 0x36; op[i] = k[i] ^ 0x5c; }
    orb_sha256_init(&c); orb_sha256_update(&c, ip, 64); orb_sha256_update(&c, msg, ml); orb_sha256_final(&c, ih);
    orb_sha256_init(&c); orb_sha256_update(&c, op, 64); orb_sha256_update(&c, ih, 32); orb_sha256_final(&c, out);
}
void orb_hex(const uint8_t *b, size_t n, char *out) {
    static const char *H = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) { out[i * 2] = H[b[i] >> 4]; out[i * 2 + 1] = H[b[i] & 15]; }
    out[n * 2] = 0;
}
int orb_ct_eq(const void *a, const void *b, size_t n) {
    const uint8_t *x = a, *y = b; uint8_t d = 0; for (size_t i = 0; i < n; i++) d |= x[i] ^ y[i]; return d == 0;
}

// ---------------- feed lines ----------------
size_t orb_feed_sign(const uint8_t *key, size_t kl, const char *json, char *out, size_t cap) {
    size_t jl = strlen(json); if (jl + 66 > cap) return 0;
    uint8_t m[32]; orb_hmac_sha256(key, kl, json, jl, m); orb_hex(m, 32, out);
    out[64] = ' '; memcpy(out + 65, json, jl + 1); return jl + 65;
}
const char *orb_feed_verify(const uint8_t *key, size_t kl, const char *line, size_t len) {
    if (len < 67 || line[64] != ' ') return NULL;
    uint8_t m[32]; char hx[65]; orb_hmac_sha256(key, kl, line + 65, len - 65, m); orb_hex(m, 32, hx);
    return orb_ct_eq(hx, line, 64) ? line + 65 : NULL;
}

// ---------------- mic frames ----------------
size_t orb_mic_frame(const uint8_t *key, size_t kl, uint32_t seq, const int16_t *pcm, int n, int ch, uint8_t *out) {
    out[0] = 'O'; out[1] = 'M'; out[2] = 1; out[3] = (uint8_t)ch;
    out[4] = seq; out[5] = seq >> 8; out[6] = seq >> 16; out[7] = seq >> 24; out[8] = n; out[9] = n >> 8; out[10] = out[11] = 0;
    size_t pl = (size_t)n * ch * 2;
    for (size_t i = 0; i < (size_t)n * ch; i++) { out[ORB_MIC_HDR + i * 2] = (uint8_t)pcm[i]; out[ORB_MIC_HDR + i * 2 + 1] = (uint8_t)((uint16_t)pcm[i] >> 8); }
    uint8_t m[32]; orb_hmac_sha256(key, kl, out, ORB_MIC_HDR + pl, m);
    memcpy(out + ORB_MIC_HDR + pl, m, ORB_MIC_TAG);
    return ORB_MIC_HDR + pl + ORB_MIC_TAG;
}

size_t orb_mic_quiet(const uint8_t *key, size_t kl, uint32_t seq, int frames, uint16_t level, uint8_t *out) {
    out[0] = 'O'; out[1] = 'M'; out[2] = 1; out[3] = 0;
    out[4] = seq; out[5] = seq >> 8; out[6] = seq >> 16; out[7] = seq >> 24; out[8] = frames; out[9] = frames >> 8; out[10] = level; out[11] = level >> 8;
    uint8_t m[32]; orb_hmac_sha256(key, kl, out, ORB_MIC_HDR, m);
    memcpy(out + ORB_MIC_HDR, m, ORB_MIC_TAG);
    return ORB_MIC_HDR + ORB_MIC_TAG;
}

// ---------------- uart ----------------
uint16_t orb_crc16(const uint8_t *d, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; i++) { c ^= (uint16_t)d[i] << 8; for (int b = 0; b < 8; b++) c = c & 0x8000 ? (uint16_t)(c << 1) ^ 0x1021 : (uint16_t)(c << 1); }
    return c;
}
size_t orb_uart_frame(uint8_t type, uint16_t seq, const void *payload, uint16_t len, uint8_t *out) {
    out[0] = 0xA5; out[1] = 0x5A; out[2] = type; out[3] = seq; out[4] = seq >> 8; out[5] = len; out[6] = len >> 8;
    if (len) memcpy(out + 7, payload, len);
    uint16_t c = orb_crc16(out + 2, 5 + len); out[7 + len] = c; out[8 + len] = c >> 8;
    return 9 + len;
}
int orb_uart_rx_byte(orb_uart_rx_t *rx, uint8_t b) {
    switch (rx->st) {
    case 0: rx->st = b == 0xA5 ? 1 : 0; return 0;
    case 1: rx->st = b == 0x5A ? 2 : (b == 0xA5 ? 1 : 0); rx->got = 0; return 0;
    case 2:
        rx->hdr[rx->got++] = b;
        if (rx->got == 5) {
            rx->type = rx->hdr[0]; rx->seq = rx->hdr[1] | rx->hdr[2] << 8; rx->len = rx->hdr[3] | rx->hdr[4] << 8; rx->got = 0;
            rx->st = rx->len > ORB_U_MAX_PAYLOAD ? 0 : 3;
        }
        return 0;
    case 3:
        rx->pl[rx->got++] = b;
        if (rx->got == rx->len + 2) {
            uint8_t tmp[5 + ORB_U_MAX_PAYLOAD]; memcpy(tmp, rx->hdr, 5); memcpy(tmp + 5, rx->pl, rx->len);
            uint16_t c = orb_crc16(tmp, 5 + rx->len), got = rx->pl[rx->len] | rx->pl[rx->len + 1] << 8;
            rx->st = 0;
            if (c == got) { rx->frames++; return 1; }
            rx->bad_crc++;
        }
        return 0;
    }
    rx->st = 0; return 0;
}

// ---------------- privacy datagram ----------------
// value text of "key": in a flat JSON object (strings without escapes, numbers); returns length, copies into out
static int jfield(const char *s, size_t len, const char *key, char *out, size_t cap, int *is_str) {
    char pat[24]; snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *e = s + len, *p = s;
    size_t pl = strlen(pat);
    for (; p + pl < e; p++) if (!memcmp(p, pat, pl)) break;
    if (p + pl >= e) return -1;
    p += pl; while (p < e && (*p == ' ' || *p == ':')) p++;
    const char *q;
    if (p < e && *p == '"') { p++; q = p; while (q < e && *q != '"') q++; *is_str = 1; }
    else { q = p; while (q < e && *q != ',' && *q != '}' && *q != ' ') q++; *is_str = 0; }
    size_t n = (size_t)(q - p); if (n + 1 > cap) return -1;
    memcpy(out, p, n); out[n] = 0; return (int)n;
}
int orb_privacy_verify(const uint8_t *key, size_t kl, const char *d, size_t len, double now_s, char *cmd, size_t cc, char *nonce, size_t nc) {
    char ts[40], sig[80]; int s1, s2, s3, s4;
    if (jfield(d, len, "cmd", cmd, cc, &s1) < 0 || jfield(d, len, "n", nonce, nc, &s2) < 0 || jfield(d, len, "ts", ts, sizeof ts, &s3) < 0 ||
        jfield(d, len, "sig", sig, sizeof sig, &s4) != 64 || !s1 || !s2 || s3) return 0;
    char body[200]; int bl = snprintf(body, sizeof body, "{\"cmd\":\"%s\",\"n\":\"%s\",\"ts\":%s}", cmd, nonce, ts);
    if (bl <= 0 || bl >= (int)sizeof body) return 0;
    uint8_t m[32]; char hx[65]; orb_hmac_sha256(key, kl, body, (size_t)bl, m); orb_hex(m, 32, hx);
    if (!orb_ct_eq(hx, sig, 64)) return 0;
    if (now_s > 0 && (atof(ts) - now_s > 30 || now_s - atof(ts) > 30)) return 0;
    return !strcmp(cmd, "on") || !strcmp(cmd, "off") || !strcmp(cmd, "status");
}
