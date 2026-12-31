// Wire formats shared by the orb, the Bluetooth bridge and (mirrored in Python) server/orb_hub.py.
//
// Feed (hub -> orb, websocket text):  "<64 hex HMAC-SHA256(orb key, json)> <json>"   json always has "seq" and "ts".
// Orb  -> feed (same socket, same form):  taps, status, night-light changes.
// Mic up (orb -> your voice server, websocket binary): 'O''M' | ver u8 | ch u8 | seq u32 | n u16 | rsv u16 | PCM16 LE
//         interleaved n*ch | first 16 bytes of HMAC-SHA256(orb key, everything before it). 16 kHz, ch 3 = mic1, mic2,
//         the reply audio the orb sent to the speaker (digital echo reference, resampled to 16 kHz).
//         ch 1 = (mic1 + mic2) >> 1, exactly the mono the voice server used to make from ch 3 (the voice server cancels echo
//         against its own reply audio; the ref channel was never used). ch 0 = quiet declaration: no PCM, n = number of
//         64 ms frames that were quiet (the voice server inserts that much silence), rsv = room floor RMS * 32768 * 16.
// UART (orb -> bridge, 2 Mbit/s 8N1, one wire): 0xA5 0x5A | type u8 | seq u16 | len u16 | payload | CRC16-CCITT(type..payload)
//         types: PCM = 44.1 kHz mono PCM16 LE, FLUSH, GAIN (u16 Q8.8), KEEP (no payload, sent every 200 ms when idle),
//         PEER (payload = speaker Bluetooth name, e.g. "My Speaker").
// Privacy (your computer -> orb, UDP 8559): {"cmd","ts","n","sig"}, sig = HMAC-SHA256 hex over
//         the sorted compact JSON of cmd/n/ts.
#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct { uint32_t s[8]; uint64_t n; uint8_t buf[64]; size_t bl; } orb_sha256_t;
void orb_sha256_init(orb_sha256_t *c);
void orb_sha256_update(orb_sha256_t *c, const void *d, size_t n);
void orb_sha256_final(orb_sha256_t *c, uint8_t out[32]);
void orb_hmac_sha256(const uint8_t *key, size_t kl, const void *msg, size_t ml, uint8_t out[32]);
void orb_hex(const uint8_t *b, size_t n, char *out);          // out: 2n+1
int  orb_ct_eq(const void *a, const void *b, size_t n);        // constant-time compare, 1 = equal

// feed lines
size_t orb_feed_sign(const uint8_t *key, size_t kl, const char *json, char *out, size_t cap);   // returns length or 0
const char *orb_feed_verify(const uint8_t *key, size_t kl, const char *line, size_t len);       // json start or NULL

// mic frames
#define ORB_MIC_HDR 12
#define ORB_MIC_TAG 16
size_t orb_mic_frame(const uint8_t *key, size_t kl, uint32_t seq, const int16_t *pcm, int n, int ch, uint8_t *out);
size_t orb_mic_quiet(const uint8_t *key, size_t kl, uint32_t seq, int frames, uint16_t level, uint8_t *out);

// uart frames
enum { ORB_U_PCM = 1, ORB_U_FLUSH = 2, ORB_U_GAIN = 3, ORB_U_KEEP = 4, ORB_U_PEER = 5 };
#define ORB_U_MAX_PAYLOAD 1024
uint16_t orb_crc16(const uint8_t *d, size_t n);
size_t orb_uart_frame(uint8_t type, uint16_t seq, const void *payload, uint16_t len, uint8_t *out);
typedef struct { int st; uint8_t type; uint16_t seq, len, got; uint8_t hdr[5]; uint8_t pl[ORB_U_MAX_PAYLOAD + 2]; uint32_t bad_crc, frames; } orb_uart_rx_t;
// feed bytes; returns 1 when a whole valid frame is in rx->type/seq/len/pl
int orb_uart_rx_byte(orb_uart_rx_t *rx, uint8_t b);

// privacy datagram: returns 1 and sets *cmd ("on"/"off"/"status") and nonce if the signature checks and the
// timestamp is within 30 s of now_s (now_s <= 0: clock not set yet, timestamp not checked)
int orb_privacy_verify(const uint8_t *key, size_t kl, const char *dgram, size_t len, double now_s, char *cmd, size_t cmdcap, char *nonce, size_t ncap);
