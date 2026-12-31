// Desktop check of the rapid-drop watchdog, using the orb's own header. cc -Wall -Werror -o /tmp/t firmware/test/feed_drops_test.c && /tmp/t
// With "replay": reads "<seconds> c|d" lines (connected / dropped) and prints each time the orb would have restarted itself.
#include <stdio.h>
#include <string.h>
#include "../main/feed_drops.h"
#define S 1000000LL
static int bad, ran;
static void want(const char *what, int got, int exp) { ran++; if (got != exp) bad++; printf("%s  %s: %d restarts, expected %d\n", got == exp ? "ok  " : "FAIL", what, got, exp); }
// n sessions, one every `gap`, first drop at `from`; returns how many times it asks for a restart
static int run(feed_drops_t *d, int n, int64_t from, int64_t gap, bool ota, bool held) {
    int f = 0; for (int k = 0; k < n; k++) { feed_drops_connected(d); f += feed_drops_ended(d, from + k * gap, ota, held); } return f;
}
int main(int c, char **v) {
    if (c > 1 && !strcmp(v[1], "replay")) {
        feed_drops_t d = {0}; double t, boot = 0; char k; int n = 0, held = 0;
        while (scanf("%lf %c", &t, &k) == 2) {
            if (k == 'c') { feed_drops_connected(&d); continue; }
            if (feed_drops_ended(&d, (int64_t)((t - boot) * S), false, held)) { printf("%.0f\n", t); n++; boot = t; held = 1; memset(&d, 0, sizeof d); }
        }
        fprintf(stderr, "%d restarts\n", n); return 0;
    }
    feed_drops_t d;
#define NEW memset(&d, 0, sizeof d)
    NEW; want("one normal reconnect", run(&d, 1, 100 * S, 0, 0, 0), 0);
    NEW; want("5 drops in 20 s", run(&d, 5, 100 * S, 5 * S, 0, 0), 0);
    NEW; want("6 drops in 25 s", run(&d, 6, 100 * S, 5 * S, 0, 0), 1);
    NEW; want("6 drops in exactly 90 s", run(&d, 6, 100 * S, 18 * S, 0, 0), 1);
    NEW; want("6 drops in 90.000005 s", run(&d, 6, 100 * S, 18 * S + 1, 0, 0), 0);
    NEW; want("a reconnect every 20 s, 500 times", run(&d, 500, 100 * S, 20 * S, 0, 0), 0);
    NEW; want("a reconnect every hour for a year", run(&d, 8760, 100 * S, 3600 * S, 0, 0), 0);
    NEW; { int f = run(&d, 5, 100 * S, S, 0, 0); want("5 drops, a quiet hour, 5 more", f + run(&d, 5, 3800 * S, S, 0, 0), 0); }
    NEW; { feed_drops_connected(&d); int f = 0; for (int k = 0; k < 600; k++) f += feed_drops_ended(&d, (100 + k) * S, 0, 0); want("hub down: 1 drop, then 599 failed tries", f, 0); }
    NEW; { int f = 0; for (int k = 0; k < 5; k++) { feed_drops_connected(&d); f += feed_drops_ended(&d, (100 + k) * S, 0, 0); f += feed_drops_ended(&d, (100 + k) * S, 0, 0); } want("two events for the same drop count once", f, 0); }
    NEW; want("50 drops while an update downloads", run(&d, 50, 100 * S, S, 1, 0), 0);
    want("  5 more right after it ends", run(&d, 5, 151 * S, S, 0, 0), 0);
    want("  and the 6th", run(&d, 1, 156 * S, S, 0, 0), 1);
    NEW; want("after its own restart: a storm in the first 10 min", run(&d, 116, 20 * S, 5 * S, 0, 1), 0);
    want("  still going at 10 min", run(&d, 1, 600 * S, 0, 0, 1), 1);
    printf("%d of %d passed\n", ran - bad, ran); return bad != 0;
}
