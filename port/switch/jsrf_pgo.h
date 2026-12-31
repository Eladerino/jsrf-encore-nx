#pragma once
/* GEN PGO: the training build's recording surface.
 *
 * jsrf_pgo_start runs once at boot in a JSRF_PGO_GENERATE build
 * (the call in switch/jsrf_switch.c is gated on the macro) and
 * starts the periodic counter dumps into <base>/pgo on the card.
 * The record pair below is the overlay menu's hand on that thread:
 * the INFO page's RECORD PGO PROFILE row, compiled in only for the
 * training build. In any other build jsrf_pgo_start is never
 * called, so the record pair is inert. */

void jsrf_pgo_start(const char *base);
void jsrf_pgo_exit_dump(void);
int  jsrf_pgo_record_get(void);
void jsrf_pgo_record_set(int on);
