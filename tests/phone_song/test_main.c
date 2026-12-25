#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "np.inc"

static int fails;
#define CHECK(x) do { if (!(x)) { fails++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

int main(int argc, char **argv)
{
    const int on = argc > 1 && argv[1][0] == '1';
    char a[96], t[192] = "-";
    unsigned s = 0, first;
    CHECK(!xbox_now_playing_last(t, sizeof t) && !strcmp(t, "-"));
    recomp_now_playing_publish("Hideki Naganuma", "Fly Like a Butterfly");
    first = xbox_now_playing_last(t, sizeof t);
    CHECK(first && !strcmp(t, "Fly Like a Butterfly"));
    CHECK(xbox_now_playing_poll(a, sizeof a, t, sizeof t, &s) == on);   /* the banner still follows its row */
    recomp_now_playing_publish(NULL, "My own track");
    CHECK(xbox_now_playing_last(t, sizeof t) == first + 1 && !strcmp(t, "My own track"));
    xbox_now_playing_enable(!on);
    CHECK(xbox_now_playing_poll(a, sizeof a, t, sizeof t, &s) == !on && xbox_now_playing_last(t, sizeof t) == first + 1);
    printf("phone_song, NOW PLAYING %s: %s\n", on ? "on" : "off", fails ? "FAILED" : "pass");
    return fails != 0;
}
