/* Appended by run.py after rumble_due and rumble_request, cut from
 * src/input/xinput_device.c. */

static int failures;
#define CHECK(cond, what) do { if (cond) printf("  ok   %s\n", what); \
    else { printf("  FAIL %s\n", what); failures++; } } while (0)

#define CAP 10000u

/* One poll: what would be sent, if anything. */
static int sent, s_lo, s_hi; static uint32_t s_dur;
static void poll(RumbleHold *r, int allowed, uint32_t now)
{
    uint16_t lo, hi; uint32_t dur;
    sent = rumble_due(r, allowed, now, CAP, &lo, &hi, &dur);
    if (sent) { s_lo = lo; s_hi = hi; s_dur = dur; }
}

int main(void)
{
    RumbleHold r = {0};
    printf("rumble_hold:\n");

    poll(&r, 1, 100);
    CHECK(sent && s_lo == 0 && s_hi == 0, "the first poll tells a new pad to be still");
    poll(&r, 1, 116);
    CHECK(!sent, "and nothing more while nothing changes");

    /* A hit: the game asks once and says nothing more until it stops. */
    rumble_request(&r, 40000, 20000, 1000);
    poll(&r, 1, 1000);
    CHECK(sent && s_lo == 40000 && s_hi == 20000, "the game's request goes to the motors");
    CHECK(s_dur == CAP, "to run until the next change, under the cap (not one second)");
    poll(&r, 1, 2500);
    CHECK(!sent, "1.5 s on, still running, nothing re-sent");
    rumble_request(&r, 0, 0, 3000);
    poll(&r, 1, 3000);
    CHECK(sent && s_lo == 0 && s_hi == 0 && s_dur == 0, "the game's stop stops it at once");

    /* A rumble the game never stops ends at the cap. */
    rumble_request(&r, 30000, 30000, 10000);
    poll(&r, 1, 10000);
    poll(&r, 1, 19999);
    CHECK(!sent, "held until just short of the cap");
    poll(&r, 1, 20000);
    CHECK(sent && s_lo == 0 && s_hi == 0, "and told to stop at the cap");

    /* The menu opens in the middle of a rumble, and shuts again. */
    rumble_request(&r, 50000, 0, 30000);
    poll(&r, 1, 30000);
    poll(&r, 0, 31000);
    CHECK(sent && s_lo == 0 && s_hi == 0, "the menu opening stops the motors");
    poll(&r, 0, 32000);
    CHECK(!sent, "and they stay still while it is open");
    poll(&r, 1, 34000);
    CHECK(sent && s_lo == 50000 && s_dur == CAP - 4000,
          "shut, the rumble comes back for what is left of its cap");
    poll(&r, 0, 35000);
    poll(&r, 1, 41000);
    CHECK(!sent || (s_lo == 0 && s_hi == 0), "shut after the cap ran out, nothing comes back");

    /* The same speeds asked again restart the cap and are re-sent. */
    rumble_request(&r, 20000, 20000, 50000);
    poll(&r, 1, 50000);
    rumble_request(&r, 20000, 20000, 55000);
    poll(&r, 1, 55000);
    CHECK(sent && s_dur == CAP, "the same speeds asked again are sent again, with a fresh cap");

    /* The RUMBLE row off: the request is kept, the motors are not told. */
    rumble_request(&r, 60000, 60000, 70000);
    poll(&r, 0, 70000);
    CHECK(sent && s_lo == 0 && s_hi == 0, "with the row off, a request leaves the motors still");

    /* A pad that took over the slot (sent_valid cleared) hears the current state. */
    rumble_request(&r, 0, 0, 80000);
    poll(&r, 1, 80000);
    r.sent_valid = 0;
    poll(&r, 1, 80100);
    CHECK(sent && s_lo == 0 && s_hi == 0, "a new pad in the slot is told the current state");

    /* The tick counter wrapping round does not stop a rumble early. */
    rumble_request(&r, 10000, 10000, 0xFFFFF000u);
    poll(&r, 1, 0xFFFFF000u);
    poll(&r, 1, 0x00000100u);
    CHECK(!sent, "a rumble across the 49-day tick wrap keeps going");

    printf("rumble_hold: %s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
