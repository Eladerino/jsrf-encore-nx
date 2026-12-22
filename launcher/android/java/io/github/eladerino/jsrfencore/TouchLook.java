package io.github.eladerino.jsrfencore;

/**
 * The look finger of the touch camera (TOUCH CAMERA: Swipe): a drag on the
 * right of the screen turns the view by distance, as in phone games, not by
 * a held push as a stick does. Plain arithmetic in window pixels, no Android
 * (TouchLookTest).
 *
 * A drag across the whole width turns the view half round at the middle
 * speed; one down the whole height tilts it a quarter turn (the engine keeps
 * its own tilt limit). A second tap close to the first, soon after it, asks
 * for the view straight behind, as the L trigger does.
 */
final class TouchLook {
    static final float[] SPEED = { 0.5f, 0.75f, 1f, 1.5f, 2f };   /* steps 1 to 5 */
    static final int DEFAULT_SPEED = 3;
    static final long DOUBLE_TAP_MS = 300;

    private float speed = 1f, w = 1f, h = 1f, slop = 1f;
    private boolean invX, invY;

    private boolean held;
    private float lastX, lastY, downX, downY;
    private boolean moved, second;
    private long tapAt = -1;
    private float tapX, tapY;

    /** Speed step 1..5, the invert switches, the window, and how far a
     *  finger may wander and still be a tap (pixels). */
    void setup(int step, boolean invertX, boolean invertY, float width, float height, float tapSlop) {
        speed = SPEED[Math.max(1, Math.min(SPEED.length, step)) - 1];
        invX = invertX;
        invY = invertY;
        w = Math.max(1f, width);
        h = Math.max(1f, height);
        slop = Math.max(1f, tapSlop);
    }

    /** A finger lands at (x, y) at time t (ms). True: it is the second tap of
     *  a double tap, so the view goes straight behind. */
    boolean down(float x, float y, long t) {
        held = true;
        moved = false;
        lastX = downX = x;
        lastY = downY = y;
        boolean twice = tapAt >= 0 && t - tapAt <= DOUBLE_TAP_MS
                && Math.hypot(x - tapX, y - tapY) <= slop * 3f;
        tapAt = -1;
        second = twice;
        return twice;
    }

    /** The finger is at (x, y): the turn since the last call, {yaw right,
     *  pitch up} in radians. */
    float[] move(float x, float y) {
        if (!held) return new float[] { 0f, 0f };
        float dx = x - lastX, dy = y - lastY;
        lastX = x;
        lastY = y;
        if (Math.hypot(x - downX, y - downY) > slop) moved = true;
        float yaw = dx / w * (float) Math.PI * speed;
        float pitch = -dy / h * (float) (Math.PI / 2) * speed;   /* drag up, look up */
        if (invX) yaw = -yaw;
        if (invY) pitch = -pitch;
        return new float[] { yaw, pitch };
    }

    /** The finger lifts at time t (ms). */
    void up(long t) {
        if (held && !moved && !second) {
            tapAt = t;
            tapX = downX;
            tapY = downY;
        } else {
            tapAt = -1;
        }
        held = false;
    }

    boolean held() { return held; }
}
