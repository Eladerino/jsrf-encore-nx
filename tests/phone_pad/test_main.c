/* The pad's side of the Encore phone (port/phone_pad.h). */
#include "phone_pad.h"
#include <stdio.h>

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static PhonePad p;
static double t;
static unsigned held;
static unsigned char b[16];
static int spray;
static unsigned in(int have, int up, unsigned d, unsigned rt) { t += 1 / 60.0; return phone_pad_take(&p, have, up, d, rt, t); }
static int out(void) { return phone_pad_poll(&p, &held, b, 16, &spray); }

int main(void)
{
    int i;
    t = 10;
    /* Not to be had: everything goes to the game. */
    in(0, 0, 0, 0); CHECK(in(0, 0, 15, 255) == 0 && out() == 0 && !spray);
    in(0, 0, 0, 0);
    /* Shut: Up is the phone's, the rest the game's. */
    CHECK(in(1, 0, 2 | 4 | 8, 0) == 0); in(1, 0, 0, 0); CHECK(out() == 0);
    CHECK(in(1, 0, 1, 0) == 1); CHECK(in(1, 0, 1, 0) == 1); CHECK(out() == 1 && b[0] == 1 && held == 1 && out() == 0);
    /* It opens under the same press, and takes all four. */
    CHECK(in(1, 1, 1 | 8, 0) == 9); CHECK(out() == 1 && b[0] == 8); CHECK(in(1, 1, 0, 0) == 0);
    /* A direction held from before it opened stays the game's. */
    in(1, 0, 4, 0); CHECK(in(1, 1, 4, 0) == 0 && out() == 0); in(1, 1, 0, 0);
    /* It shuts with one held: the game never sees the tail. */
    in(1, 1, 2, 0); out(); CHECK(in(0, 0, 2, 0) == 2); CHECK(in(0, 0, 2 | 1, 0) == 2); CHECK(in(0, 0, 0, 0) == 0); CHECK(in(0, 0, 2, 0) == 0);
    in(0, 0, 0, 0);
    /* A spray, once a pull; a resting trigger is none. */
    in(1, 1, 0, 20); out(); CHECK(!spray); in(1, 1, 0, 200); in(1, 1, 0, 255); out(); CHECK(spray); out(); CHECK(!spray);
    in(1, 1, 0, 0);
    /* Held across a gap (a load, Encore's menu): not a press. */
    t += 3; CHECK(in(1, 0, 1, 0) == 0 && out() == 0); in(1, 0, 0, 0); CHECK(in(1, 0, 1, 0) == 1 && out() == 1); in(1, 1, 0, 0);
    /* Nobody asking: the queue fills and stops. */
    for (i = 0; i < 100; i++) { in(1, 1, 2, 0); in(1, 1, 0, 0); }
    CHECK(out() == 16 && out() == 0);
    printf("phone_pad: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
