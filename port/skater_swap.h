/* Change skater from anywhere in the streets (skater_swap.c).
 *
 * The game can already do this, in one kind of place: at a sprayed change
 * spot, START opens the pause screen with Change Player and Save on it, and
 * picking a skater runs a chain of its own that lets the old skater's
 * files go, loads the new one's and starts the same mission again. Every
 * hard part (memory, voices, tags, the save) is in that chain, so this
 * swaps nothing itself. It asks the game for that same screen from where
 * the player stands, and lends it one thing: the place to come back to.
 *
 * The chain takes that place from a record in the mission's own data, the
 * change spot's, by its number. While a change runs the record holds where
 * the skater last stood on solid ground; once the new skater is in play
 * the record's own bytes go back.
 *
 * The addresses and layouts were read from two public decompilations of
 * this same executable, Jet2Decomp and jsrf-decomp (NOTICE), and agree in
 * both. Every pointer read from the game is checked before it is followed. */
#ifndef JSRF_SKATER_SWAP_H
#define JSRF_SKATER_SWAP_H

#include <stdint.h>

/* Ask for the screen. Any thread. Nothing happens unless skater_swap_ready.
 * It opens once every button is up, or not at all if no safe moment comes
 * in SKATER_SWAP_WAIT seconds: a press before a fall should not go off half
 * a minute later. */
void skater_swap_request(void);
#define SKATER_SWAP_WAIT 3.0

/* Whether a request made now would open it: what the menu's row dims by.
 * Any thread. */
int skater_swap_ready(void);

/* Once per update of the mission object at flow, before the game's own.
 * mem is guest memory (host pointer to guest VA 0). pad_down: a button is
 * down, so the press that asked can't also be read as a pick. */
void skater_swap_step(uint8_t *mem, uint32_t flow, double now, int pad_down);

/* Right after the game's update. Returns the pause screen the step just
 * before asked for, its cursor on Change Player and ready for the game's
 * own "select", or 0. */
uint32_t skater_swap_after(uint8_t *mem, uint32_t flow);

#endif
