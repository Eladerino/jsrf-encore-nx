/* phone_map.h -- what the Encore phone's MAP shows, out of the game.
 *
 * The map itself is the pause screen's own model of the area, read from the
 * disc's Media\Disp\map files the first time the phone wants it and drawn
 * small once (src/nv2a_dk/dk_phone_map.h), on a thread of its own. The marks
 * are what the pause screen puts on it, by its own rules: you, the souls
 * that are out and not picked up, and the spots with a mark still to spray.
 *
 * The addresses and layouts are Jet2Decomp's (NOTICE): CPauseMap at
 * 0x00113C40, the tag manager at 0x002314B0, the souls at 0x001F9138. Every
 * pointer read from the game is checked before it is followed. */
#ifndef JSRF_PHONE_MAP_H
#define JSRF_PHONE_MAP_H

#include <stdint.h>
#include "dk_phone_map.h"

/* An area's id as the mission has it: which map file, which model in it, and
 * its row in the camera tables. 0 for one with no map. The Garage is id 0, a
 * place like any other here: its map is in stage00, among the art of the
 * menus that open there, and its cameras are the tables' last row. */
typedef struct { uint32_t file, model, row; } PhoneMapArea;
int phone_map_area(uint32_t stage_id, PhoneMapArea *a);
int phone_map_camera(const uint8_t *mem, uint32_t row, PhMapCam *cam);

/* The marks as they stand. skater: player one's object, or 0. */
void phone_map_marks(const uint8_t *mem, uint32_t skater, PhMarks *k);

/* The places named round the map; the rest of k is left alone. */
void phone_map_names(const uint8_t *mem, uint32_t flow, PhMarks *k);

/* Once per update of the mission, in play or not, on the game's thread. */
void phone_map_step(const uint8_t *mem, uint32_t flow, int in_play, double now);

/* On the same thread, while a mission's briefing holds the game: that the area
 * with this id is the one, and its map wanted now. */
void phone_map_want(const uint8_t *mem, uint32_t stage_id, double now);

/* What the briefing's map has on it besides the mission's own list, by the
 * mission's kind: the tags still to spray, the people to talk to, a ball, a
 * flag. at is in the world's units and what each is one of BRIEF_. How many. */
enum { BRIEF_TAG = 0, BRIEF_FLAG = 5, BRIEF_BALL = 6, BRIEF_PERSON = 7 };
int phone_map_brief(const uint8_t *mem, uint32_t kind, unsigned char *what, float (*at)[3], int most);

/* The phone's side, on the overlay's thread. */
enum { PHONE_MAP_NONE, PHONE_MAP_READING, PHONE_MAP_READY };
int phone_map_state(void);              /* asks for nothing */
int phone_map_garage(void);             /* the area being played is the Garage */
const PhMap *phone_map_get(void);       /* and wants it, from now on; good until the next call */
int phone_map_marks_get(PhMarks *k);

/* The skaters' portraits, for the Deck's page that changes skater: read once,
 * after an area's map has been, and kept. Wanted by its own get, as an area's is. */
int phone_faces_state(void);
const PhFaces *phone_faces_get(void);

/* A file of the disc, whole, on the heap; recomp_manual.c. */
uint8_t *phone_map_file(const char *guest_path, size_t *n);

#endif
