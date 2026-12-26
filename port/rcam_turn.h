/* The right-stick camera made on the game's own camera (rcam_turn.c): the
 * pure part, with no game in it. The hooks are in recomp_manual.c, around
 * sub_000A6100, the follow camera's post step.
 *
 * The turn is made on the camera itself: the eye the skating, wall ride
 * and grind cameras (modes 3, 4 and 5) keep from frame to frame is turned
 * round the skater before the post step, so the game's own wall test
 * applies to it, and its own following brings it back as you skate. The
 * tilt goes on the frame's eye after the post step, tested with the game's
 * own line test and brought in to what it meets. The other cameras work
 * their eye out afresh each frame, so there the picture is turned instead:
 * what the camera published, after the game placed it.
 * Turning the kept eye before the post step is ReJet's idea (credited in
 * NOTICE); the code and the heading hold are this port's own.
 *
 * Nothing here calls back into the guest-register code (recomp_manual.c).
 * The Switch build pins the guest's registers in w19-w25
 * (templates/runtime/recomp_guest_regs.h), which a file compiled without
 * them (this one) uses for its own, so a callback from here would find them
 * changed. recomp_manual.c makes the wall test itself and hands the result
 * in. */
#ifndef JSRF_RCAM_TURN_H
#define JSRF_RCAM_TURN_H

/* Turn eye about the upright line through centre by yaw radians, keeping
 * its height and its distance across. A positive yaw turns the view right:
 * in the game's left-handed world, y up, the right of (x, z) is (z, -x),
 * the same turn the right-stick camera makes of the picture, so the stick
 * feels the same either way. The heading the game takes from the eye to
 * what it looks at (atan2 of x over z) goes up by yaw. */
void rcam_turn_about(float eye[3], const float centre[3], float yaw);

/* Raise or lower eye about tgt by pitch radians, keeping its distance and
 * its direction across: a positive pitch looks up, which lowers the eye.
 * Its elevation above tgt is kept within el_min..el_max, widened to take in
 * where it starts, so a tilt never forces the eye past where the game put
 * it. As the right-stick camera tilts the picture. */
void rcam_tilt_about(const float tgt[3], float eye[3], float pitch, float el_min, float el_max);

/* The eye after a wall test found the line from tgt to it open for share
 * open (0..1) of its length: brought in to margin short of what it met. 1
 * if it was moved or had nothing to meet, 0 if that would put it nearer
 * tgt than least (the caller then keeps the eye the game's own wall test
 * cleared, untilted). margin and least are in the world's units. */
int rcam_pull_in(const float tgt[3], float eye[3], double open, double margin, double least);

/* Tracking's heading hold. With the turn made on the game's own camera,
 * the heading the skater steers by (the camera's +0x228, published from
 * the eye) turns with the camera, which is what the Camera choice wants.
 * Tracking wants a held direction to keep its course while the view
 * turns, so the published heading is held at what it was when the turn
 * began, for as long as the movement stick stays held. Let go of the
 * movement stick, or pull the L trigger, and the hold ends: the next push
 * goes where the camera now looks. */
typedef struct {
    int holding;    /* the published heading is held */
    int heading;    /* at this, in the game's units (0x10000 a turn) */
} RcamHold;
/* One update: turning (the right stick turns the camera now), moving (the
 * movement stick is held), recentre (the L trigger), heading (the heading
 * the game published last, read only when a hold starts). 1 while the
 * heading is to be held at l->heading. */
int rcam_hold_step(RcamHold *h, int turning, int moving, int recentre, int heading);

/* An angle in radians, brought to -pi..pi. */
float rcam_wrap(float a);
/* The heading the game takes from eye to at: atan2 of x over z, radians. */
float rcam_heading(const float eye[3], const float at[3]);

/* WHEN YOU LET GO: STAYS PUT. The view's direction in the world, held from
 * a turn on until something lets it go (the L trigger, a double tap, a
 * camera the game points itself). */
typedef struct {
    int   set;
    float at;       /* radians, as rcam_heading */
} RcamStay;
/* One update: turn is this frame's turn, heading where the game's camera
 * looks before it. What to turn that camera by: 0 while nothing is held. */
float rcam_stay_step(RcamStay *s, float turn, float heading);

/* WHEN YOU LET GO: BACK AS YOU SKATE, for a turn or a tilt the game's
 * camera does not carry itself. What is left of it once the skater has
 * moved by moved, with the eye r away: what a tether of that length does
 * behind something moving straight ahead, so it stands still when the
 * skater does. */
float rcam_trail(float turn, float moved, float r);

/* CAMERA FEEL: CLOSE. The eye brought nearer to tgt and lower: k is how
 * much of it (0..1), feet the skater's own height, lift how far the game
 * has raised the eye for a skater in the air, half of it taken back. */
#define RCAM_CLOSE_ACROSS 0.78f
#define RCAM_CLOSE_HEIGHT 0.80f
#define RCAM_CLOSE_LIFT   0.50f
void rcam_close(const float tgt[3], float eye[3], float feet, float lift, float k, float el_min);

#endif
