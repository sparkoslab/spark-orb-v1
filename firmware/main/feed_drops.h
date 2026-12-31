// Rapid-drop watchdog. A stalled download can leave the radio passing small packets and losing big ones: the feed
// connects, gets the small "hello", drops, connects again, for as long as 3 hours. Every hello resets the 180 s no-feed
// watchdog, so that one never fires; a restart is what ended it. Plain C, no ESP-IDF: firmware/test/feed_drops_test.c runs it on a desktop.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define DROPS_N 6                       // sessions lost...
#define DROPS_WIN_US 90000000LL         // ...inside this window = restart. The storms on record lose one every 4 to 30 s
#define DROPS_HOLD_US 600000000LL       // after a restart by this watchdog, none again for 10 min: if the hub is what keeps dropping us, restarting can't help
typedef struct { int64_t t[DROPS_N]; int i, n; bool up; } feed_drops_t;

static inline void feed_drops_connected(feed_drops_t *d) { d->up = true; }

// Call on every "session is over" event, now = time since boot. True = restart now.
// Only a session that had connected counts: the socket also reports "disconnected" for each failed try (one a second while the hub is down).
static inline bool feed_drops_ended(feed_drops_t *d, int64_t now, bool ota_busy, bool held) {
    if (!d->up) return false;
    d->up = false;
    if (ota_busy) { d->n = d->i = 0; return false; }       // a download is running: never cut it off, and start counting afresh after it
    d->t[d->i] = now; d->i = (d->i + 1) % DROPS_N; if (d->n < DROPS_N) d->n++;
    if (d->n < DROPS_N || now - d->t[d->i] > DROPS_WIN_US) return false;      // t[i] is now the oldest of the six
    return !(held && now < DROPS_HOLD_US);
}
