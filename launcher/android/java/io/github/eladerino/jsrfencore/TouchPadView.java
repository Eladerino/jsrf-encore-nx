package io.github.eladerino.jsrfencore;

import android.content.Context;
import android.graphics.Canvas;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.DashPathEffect;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.DisplayCutout;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * The on-screen controls, as on the iPhone (port/ios/jsrf_ios.m, NvTouchPad).
 *
 * A stick under the left thumb -- wherever it lands on the left half of the
 * screen is the stick's centre, and it moves the pad's left stick by as far
 * as it goes (the skater's speed follows) -- and the pad's buttons under the
 * right: A B X Y as on the controller, R (talk, spray) and L above them and
 * above the stick, and the Xbox's White and Black, lettered. A thumb can
 * slide from one button to the next. The stick's click is a pill of its
 * own beside the stick (TouchClick), within the steering thumb's reach.
 * Back and Start are at the top, the
 * settings at the top left (shown with a controller too). Drawn, not
 * images, in Encore's look (ENCORE-LOOK.md): charcoal discs with an ink
 * keyline, yellow while held, a tape reel for the stick, black strips for
 * Back and Start.
 *
 * What is held goes to the engine through JsrfActivity.nativeTouch
 * (port/android/jsrf_android.c), in the bits and order the input layer
 * reads (src/input/xinput_device.c, kb_merge).
 *
 * How they look and feel is set on the Encore menu's TOUCH page (opacity,
 * size, swap sides, vibration, the left stick's type, size, push, dead
 * zone and speed curve, the touch camera), read from the settings file
 * each time the menu closes (loadSettings). Its MOVE AND RESIZE CONTROLS
 * row opens the layout editor here (startEditing): drag a control to move
 * it, pinch or Smaller / Bigger to size it, Hide / show, Reset all, Done.
 * That editor, its toolbar and its per-orientation layout are Dan's
 * design, from Phantom Tracks' on-screen controls (DsPad.java), used with
 * his leave and credited in the README; this is its own code for JSRF.
 */
final class TouchPadView extends View {
    interface Listener {
        void onSettings();
        /** The Encore menu has closed (its TOUCH page may have changed something). */
        void onMenuClosed();
    }

    /* The keyboard's bits (nv2a_gl.c, xinput_device.c); the stick
     * click's is TouchClick's, the keyboard's C key. */
    static final int KB_UP = 1, KB_DOWN = 2, KB_LEFT = 4, KB_RIGHT = 8, KB_START = 16, KB_BACK = 32,
            KB_L3 = TouchClick.BIT;

    private static final int A = 0, B = 1, X = 2, Y = 3, R = 4, L = 5, BLACK = 6, WHITE = 7, COUNT = 8;
    /* 0.2.9: the Xbox's Black and White buttons by name (a filled and a
     * hollow dot read as nothing on a phone). */
    private static final String[] LABEL = { "A", "B", "X", "Y", "R", "L", "BLACK", "WHITE" };
    /* Where each goes among the analog buttons: A B X Y Black White LT RT. */
    private static final int[] ANALOG = { 0, 1, 2, 3, 7, 6, 4, 5 };
    /* SLID: a finger that started on a button and slid off onto empty
     * glass; it holds nothing until it slides onto a button again. */
    private static final int STICK = -1, LOOK = -2, RSTICK = -3, SLID = -4, P_BACK = 100, P_START = 101, P_GEAR = 102, P_PHONE = 103, P_L3 = 104, PHONE = -5;
    /* TOUCH CAMERA: what the camera's half does when the camera is on the right stick. */
    static final int CAM_SWIPE = 0, CAM_STICK = 1, CAM_OFF = 2;
    private static final String GEAR = "⚙︎";
    private static final int MAXP = 12;

    /* The controls the layout editor moves, sizes and hides, each kept by
     * its id: A B X Y move together, the rest one by one. The gear (the
     * way into the menu) can be moved and sized but never hidden. */
    private static final int C_ABXY = 0, C_R = 1, C_BLACK = 2, C_L = 3, C_WHITE = 4, C_STICK = 5,
            C_BACK = 6, C_START = 7, C_GEAR = 8, C_L3 = 9, NC = 10;
    private static final String[] CID = { "abxy", "r", "black", "l", "white", "stick", "back", "start", "gear", "l3" };
    /* Which control each button is part of. */
    private static final int[] OWNER = { C_ABXY, C_ABXY, C_ABXY, C_ABXY, C_R, C_L, C_BLACK, C_WHITE };

    /* The TOUCH page's steps (nv2a_dk_menu.c, k_touch_rows), by number;
     * the defaults are the menu's. */
    private static final float[] OPACITY = { 0.85f, 0.6f, 0.4f, 0.25f };
    private static final float[] SIZE = { 0.85f, 1f, 1.2f, 1.4f };
    private static final float[] STICK_SIZE = { 0.75f, 1f, 1.2f, 1.4f }, STICK_PUSH = { 0.6f, 1f, 1.5f },
            STICK_DEAD = { 0f, 0.1f, 0.25f }, STICK_RUN = { 2f, 1f, 0.5f, 0f };
    /* A thumb lands off-centre: what it can hit is a little larger than what is drawn. */
    private static final float HIT_GROW = 1.3f;

    /* Encore's look (ENCORE-LOOK.md, Claude's design), the kit's colours:
     * charcoal discs with an ink keyline and kit lettering, yellow while
     * held, a reel for the stick, black strips for BACK and START. Places,
     * sizes, touch areas and the opacity setting are unchanged. */
    private static final int PLATE_T = Color.rgb(40, 41, 54);
    private static final int PLATE_B = Color.rgb(18, 18, 26);
    private static final int INK = Color.rgb(12, 12, 18);
    private static final int YEL_T = Color.rgb(255, 230, 70);
    private static final int YEL_B = Color.rgb(246, 172, 0);
    private static final int PAPER = Color.rgb(248, 248, 242);
    private static final int CYA_T = Color.rgb(124, 238, 255);
    private static final int CYA_B = Color.rgb(16, 172, 226);
    /* The disc gradient being drawn (places repeat from frame to frame). */
    private Shader mDiscShader;
    private float mDiscR = -1, mDiscY;
    private boolean mDiscHeld;

    private final Listener mListener;
    private final float dp;
    private final boolean mTablet;
    private final Handler mUi = new Handler(Looper.getMainLooper());
    private final SharedPreferences mLay;
    private final Paint mFill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint mLine = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint mText = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final DashPathEffect mDash;

    private final float[] cx = new float[COUNT], cy = new float[COUNT], rad = new float[COUNT];
    /* Each button's place in its control at size 1 (A B X Y round their centre). */
    private final float[] offX = new float[COUNT], offY = new float[COUNT], baseRad = new float[COUNT];
    private final boolean[] mHeld = new boolean[COUNT];
    private final RectF mBack = new RectF(), mStart = new RectF(), mGear = new RectF(), mL3 = new RectF();

    /* Each control: where it is, its own size, and whether it is hidden. */
    private final float[] ccx = new float[NC], ccy = new float[NC], cscale = new float[NC];
    private final boolean[] chide = new boolean[NC];
    private float mReach0;              /* the stick's radius at its own size 1 */

    /* The pointers being followed, and what each is on: a button, the stick,
     * or one of the pills. */
    private final int[] mPtr = new int[MAXP], mOn = new int[MAXP];
    private int mStickPtr = -1;
    private final TouchStick mLeft = new TouchStick();
    private float mHomeX, mHomeY, mReach;
    private int mInL, mInT, mInR, mInB;

    private boolean mControls;          /* the pad and Start / Back showing */
    private int mPills;                 /* Start / Back and the stick click held */
    private final long[] mPillDown = new long[3];
    private final int[] mPillSeq = new int[3];
    private boolean mGearDown;

    /* The TOUCH page's settings (loadSettings). */
    private int mOpacity = 1, mSize = 1, mStickSize = 1, mPush = 1, mDead = 0, mRun = 1;
    private boolean mSwap, mVibrate = true, mFloat = true, mFollow = true, mStickHide;

    /* The Encore menu (native, drawn by the engine) is open: every finger
     * goes to it as fractions of the view and the pad is hidden. The
     * engine can close the menu by itself (its Close row, a tap beside the
     * panel, Back), so whether it is open is asked a few times a second. */
    private boolean mMenu;
    private int mMenuPtr = -1;
    private final Runnable mMenuPoll = new Runnable() {
        @Override public void run() {
            phonePoll();
            boolean open = JsrfActivity.nativeMenuIsOpen();
            if (open != mMenu) setMenu(open);
            mUi.postDelayed(this, mMenu ? 120 : mPhone != 0 ? 60 : 250);   /* shut but to hand too: a pad opening shows its box within 60 ms */
        }
    };

    /* The flip phone (native, drawn by the engine): 0 not to be had now, 1
     * shut, 2 up, and then where, in the view's pixels. Its button stands
     * beside the gear; a finger that lands on it is its own from then on,
     * and reaches neither the stick, the camera nor the game. */
    private int mPhone, mPhonePtr = -1;
    private final RectF mPhoneBox = new RectF(), mPhonePill = new RectF();
    private final float[] mBox4 = new float[4];
    private boolean mPhoneDown;
    private float mControlsSent = -1f;

    private void phonePoll() {
        int s = mMenu || mEdit ? 0 : JsrfActivity.nativePhoneWhere(mBox4);
        float W = getWidth(), H = getHeight(), end = phoneBeside();
        if (end != mControlsSent) {
            mControlsSent = end;
            JsrfActivity.nativePhoneControls(end);
        }
        if (s == 2) mPhoneBox.set(mBox4[0] * W, mBox4[1] * H, mBox4[2] * W, mBox4[3] * H);
        if (s != mPhone) {
            mPhone = s;
            invalidate();
        }
    }

    /* Where the phone is to stand clear of: the right end of the controls on
     * the left half, as a fraction of the width. 0 with none there, or with
     * a controller: the phone then has the corner to itself. */
    private float phoneBeside() {
        float W = getWidth(), end = 0;
        if (!mControls || mEdit || W <= 0) return 0;
        if (!chide[C_STICK] && !(mFloat && mStickHide) && mHomeX < W * 0.5f) end = mHomeX + mReach;
        if (!chide[C_L3] && mL3.centerX() < W * 0.5f) end = Math.max(end, mL3.right);
        for (int i = 0; i < COUNT; i++)
            if (!chide[OWNER[i]] && cx[i] < W * 0.5f) end = Math.max(end, cx[i] + rad[i]);
        return Math.min(end / W, 1f);
    }

    private void phoneTouch(float x, float y, int what) {
        JsrfActivity.nativePhoneTouch(x / Math.max(1, getWidth()), y / Math.max(1, getHeight()), what);
    }

    /* The camera's half: a look finger (Swipe) or a floating right stick (Stick). */
    private final TouchLook mLook = new TouchLook();
    private final TouchStick mRight = new TouchStick();
    private int mLookPtr = -1;
    private float mRightAtX, mRightAtY;
    private boolean mCamOn;
    private int mCamMode = CAM_SWIPE, mLookSpeed = TouchLook.DEFAULT_SPEED;
    private boolean mInvX, mInvY;

    /* The layout editor (startEditing): the control picked, the finger
     * dragging it (and where on it that finger took hold), a second finger
     * pinching it, and the toolbar. */
    private boolean mEdit;
    private int mSel = -1, mDragPtr = -1, mPinchPtr = -1, mToolDown = -1;
    private float mGrabDX, mGrabDY, mPinchD0, mPinchS0;
    private static final String[] TOOLS = { "SMALLER", "BIGGER", "HIDE / SHOW", "RESET ALL", "DONE" };
    private static final int T_SMALLER = 0, T_BIGGER = 1, T_HIDE = 2, T_RESET = 3, T_DONE = 4;
    private final RectF[] mTool = new RectF[TOOLS.length];
    private float mToolText;

    TouchPadView(Context c, Listener l) {
        super(c);
        mListener = l;
        dp = c.getResources().getDisplayMetrics().density;
        mTablet = c.getResources().getConfiguration().smallestScreenWidthDp >= 600;
        mLay = c.getSharedPreferences("touch_layout", Context.MODE_PRIVATE);
        mLine.setStyle(Paint.Style.STROKE);
        mText.setTextAlign(Paint.Align.CENTER);
        mDash = new DashPathEffect(new float[] { 6 * dp, 5 * dp }, 0);
        for (int i = 0; i < MAXP; i++) mPtr[i] = -1;
        for (int i = 0; i < TOOLS.length; i++) mTool[i] = new RectF();
        setWillNotDraw(false);
        setHapticFeedbackEnabled(true);
        loadSettings();
    }

    /** The pad and Start / Back, or (with a controller) the settings button alone. */
    void setControls(boolean on) {
        if (on == mControls) return;
        mControls = on;
        reset();
        place();
    }

    /** The TOUCH page's settings, from the settings file (each time the menu closes). */
    void loadSettings() {
        Context c = getContext();
        mOpacity = clampStep(Settings.get(c, "touch_opacity", 3), OPACITY.length);
        mSize = clampStep(Settings.get(c, "touch_size", 1), SIZE.length);
        mSwap = Settings.get(c, "touch_swap", 0) != 0;
        mVibrate = Settings.get(c, "touch_vibrate", 1) != 0;
        mFloat = Settings.get(c, "stick_float", 1) != 0;
        mStickSize = clampStep(Settings.get(c, "stick_size", 1), STICK_SIZE.length);
        mPush = clampStep(Settings.get(c, "stick_push", 1), STICK_PUSH.length);
        mDead = clampStep(Settings.get(c, "stick_dead", 0), STICK_DEAD.length);
        mRun = clampStep(Settings.get(c, "stick_run", 1), STICK_RUN.length);
        mFollow = Settings.get(c, "stick_follow", 1) != 0;
        mStickHide = Settings.get(c, "stick_hide", 0) != 0;
        mLeft.floor(0f);
        mLeft.feel(STICK_DEAD[mDead], STICK_RUN[mRun]);
        mLeft.follow(mFollow);
        reset();
        place();
    }

    private static int clampStep(int v, int n) {
        return Math.max(0, Math.min(n - 1, v));
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        if (JsrfActivity.nativeHasMenu()) mUi.post(mMenuPoll);
    }

    @Override
    protected void onDetachedFromWindow() {
        mUi.removeCallbacks(mMenuPoll);
        super.onDetachedFromWindow();
    }

    /** Whether the Encore menu is open (see mMenu). */
    void setMenu(boolean on) {
        if (on == mMenu) return;
        if (!on && mMenuPtr >= 0) JsrfActivity.nativeMenuTouch(0f, 0f, false);
        mMenu = on;
        mMenuPtr = -1;
        reset();
        if (!on && mListener != null) mListener.onMenuClosed();
    }

    boolean menuOpen() {
        return mMenu;
    }

    /** The touch camera: whether the camera is on the right stick, what the
     *  camera's half does (CAM_SWIPE, CAM_STICK or CAM_OFF), CAMERA SPEED in
     *  percent and the invert switches, which the controller's stick shares. */
    void setCamera(boolean on, int mode, int speed, boolean invX, boolean invY) {
        mCamOn = on;
        mCamMode = mode;
        mLookSpeed = speed;
        mInvX = invX;
        mInvY = invY;
        reset();
    }

    private boolean camHere() {
        return mCamOn && mCamMode != CAM_OFF;
    }

    /** Nothing held (the app is going away, a dialog is coming up). */
    void reset() {
        for (int i = 0; i < MAXP; i++) mPtr[i] = -1;
        mStickPtr = -1;
        mLeft.up();
        mLookPtr = -1;
        mLook.up(0);
        mRight.up();
        JsrfActivity.nativeTouchRstick(0, 0, false);
        mPills = 0;
        mGearDown = false;
        mPhoneDown = false;
        if (mPhonePtr >= 0) phoneTouch(0f, 0f, 3);
        mPhonePtr = -1;
        publish();
    }

    /* ---- the layout editor ------------------------------------------------ */

    /** The layout editor (the TOUCH page's MOVE AND RESIZE CONTROLS). */
    void startEditing() {
        reset();
        mEdit = true;
        mSel = -1;
        mDragPtr = mPinchPtr = mToolDown = -1;
        place();
    }

    boolean editing() {
        return mEdit;
    }

    private String orient() {
        return TouchLayout.orientation(getWidth(), getHeight());
    }

    private void saveControl(int c) {
        float W = getWidth(), H = getHeight();
        if (W <= 0 || H <= 0) return;
        mLay.edit().putString("lay_" + orient() + "_" + CID[c],
                TouchLayout.format(TouchLayout.spotOf(ccx[c], ccy[c], W, H, cscale[c]))).apply();
    }

    private void saveHidden(int c) {
        mLay.edit().putBoolean("hide_" + orient() + "_" + CID[c], chide[c]).apply();
    }

    private void resetLayout() {
        SharedPreferences.Editor e = mLay.edit();
        String o = orient();
        for (String id : CID) {
            e.remove("lay_" + o + "_" + id);
            e.remove("hide_" + o + "_" + id);
        }
        e.apply();
        mSel = -1;
        place();
    }

    /* ---- layout ---------------------------------------------------------- */

    @Override
    public WindowInsets onApplyWindowInsets(WindowInsets in) {
        /* Out of the way of the camera's notch, as the iPhone's safe area. */
        int l = 0, t = 0, r = 0, b = 0;
        if (Build.VERSION.SDK_INT >= 30) {
            android.graphics.Insets c = in.getInsets(WindowInsets.Type.displayCutout());
            l = c.left; t = c.top; r = c.right; b = c.bottom;
        } else if (Build.VERSION.SDK_INT >= 28) {
            DisplayCutout c = in.getDisplayCutout();
            if (c != null) {
                l = c.getSafeInsetLeft(); t = c.getSafeInsetTop();
                r = c.getSafeInsetRight(); b = c.getSafeInsetBottom();
            }
        }
        if (l != mInL || t != mInT || r != mInR || b != mInB) {
            mInL = l; mInT = t; mInR = r; mInB = b;
            place();
        }
        return super.onApplyWindowInsets(in);
    }

    @Override
    protected void onSizeChanged(int w, int h, int ow, int oh) {
        super.onSizeChanged(w, h, ow, oh);
        place();
    }

    /* Where everything goes: first where it starts (the Size setting, Swap
     * sides), then where the player put it and how large, for this way the
     * phone is held. */
    private void place() {
        float W = getWidth(), H = getHeight();
        if (W <= 0 || H <= 0) return;
        float g = SIZE[mSize];
        float r = (mTablet ? 38 : 31) * dp * g, small = r * 0.78f, gap = r * 1.78f;
        float bottom = Math.max(mInB, 10 * dp);
        float bx = W - mInR - 22 * dp - gap - r, by = H - bottom - 12 * dp - gap - r;
        offX[A] = 0;    offY[A] = gap;
        offX[B] = gap;  offY[B] = 0;
        offX[X] = -gap; offY[X] = 0;
        offX[Y] = 0;    offY[Y] = -gap;
        for (int i = A; i <= Y; i++) baseRad[i] = r;
        baseRad[R] = r; baseRad[L] = r; baseRad[BLACK] = small; baseRad[WHITE] = small;
        float[] dx = new float[NC], dy = new float[NC];
        dx[C_ABXY] = bx;                  dy[C_ABXY] = by;
        dx[C_R] = bx - gap * 1.25f;       dy[C_R] = by - gap * 2.15f;
        dx[C_BLACK] = bx + gap * 0.55f;   dy[C_BLACK] = by - gap * 2.3f;
        mReach0 = (mTablet ? 72 : 60) * dp * g * STICK_SIZE[mStickSize];
        dx[C_STICK] = mInL + 26 * dp + mReach0;
        dy[C_STICK] = H - bottom - 16 * dp - mReach0;
        dx[C_L] = dx[C_STICK] + mReach0 * 0.15f;  dy[C_L] = dy[C_STICK] - mReach0 - gap * 1.25f;
        dx[C_WHITE] = dx[C_L] + gap * 1.5f;       dy[C_WHITE] = dy[C_L] - gap * 0.15f;
        /* The stick's click: a pill beside the stick on its centre
         * line, its near edge a little clear of the disc (TouchClick).
         * L above the stick leaves no room over it, and the stick's
         * own thumb is already beside it. */
        dx[C_L3] = TouchClick.centreX(dx[C_STICK], mReach0, 10 * dp, pillSize("L3", 15, 1f)[0] / 2);
        dy[C_L3] = dy[C_STICK];
        if (mSwap) {
            /* Left-handed: the stick and its shoulder on the right, A B X Y on the left. */
            for (int c : new int[] { C_ABXY, C_R, C_BLACK, C_STICK, C_L, C_WHITE, C_L3 }) dx[c] = W - dx[c];
        }
        float top = mInT + 8 * dp;
        pill(mBack, "BACK", 15, 1f, W / 2 - 8 * dp, top, true);
        pill(mStart, "START", 15, 1f, W / 2 + 8 * dp, top, false);
        pill(mGear, GEAR, 24, 1f, mInL + 8 * dp, top, false);
        dx[C_BACK] = mBack.centerX();   dy[C_BACK] = mBack.centerY();
        dx[C_START] = mStart.centerX(); dy[C_START] = mStart.centerY();
        dx[C_GEAR] = mGear.centerX();   dy[C_GEAR] = mGear.centerY();

        String o = TouchLayout.orientation(W, H);
        for (int c = 0; c < NC; c++) {
            float[] spot = TouchLayout.parse(mLay.getString("lay_" + o + "_" + CID[c], null));
            if (spot != null) {
                float[] p = TouchLayout.pointOf(spot, W, H);
                ccx[c] = p[0];
                ccy[c] = p[1];
                cscale[c] = spot[3];
            } else {
                ccx[c] = dx[c];
                ccy[c] = dy[c];
                cscale[c] = 1f;
            }
            chide[c] = c != C_GEAR && mLay.getBoolean("hide_" + o + "_" + CID[c], false);
        }
        members();

        if (mEdit) tools();

        /* A thumb that starts at the screen's edge is not the system's Back
         * gesture down where the controls are (Android lets an app keep
         * 200 dp of each side). */
        if (Build.VERSION.SDK_INT >= 29) {
            List<Rect> keep = new ArrayList<>();
            if (mControls || mEdit) {
                int h0 = (int) (H - 200 * dp);
                keep.add(new Rect(0, h0, (int) (W / 2), (int) H));
                keep.add(new Rect((int) (W / 2), h0, (int) W, (int) H));
            }
            setSystemGestureExclusionRects(keep);
        }
        /* Where things are, on the screen (for the tests that tap them). */
        int[] at = new int[2];
        getLocationOnScreen(at);
        Log.i("JSRF", String.format(Locale.ROOT,
                "touch layout %dx%d at %d,%d: back %d,%d start %d,%d gear %d,%d a %d,%d",
                (int) W, (int) H, at[0], at[1],
                at[0] + (int) mBack.centerX(), at[1] + (int) mBack.centerY(),
                at[0] + (int) mStart.centerX(), at[1] + (int) mStart.centerY(),
                at[0] + (int) mGear.centerX(), at[1] + (int) mGear.centerY(),
                at[0] + (int) cx[A], at[1] + (int) cy[A]));
        invalidate();
    }

    /* Each button, the stick and the pills, from their control's place and size. */
    private void members() {
        for (int i = 0; i < COUNT; i++) {
            int c = OWNER[i];
            float s = cscale[c];
            cx[i] = ccx[c] + offX[i] * s;
            cy[i] = ccy[c] + offY[i] * s;
            rad[i] = baseRad[i] * s;
        }
        mHomeX = ccx[C_STICK];
        mHomeY = ccy[C_STICK];
        mReach = mReach0 * cscale[C_STICK];
        pillAt(mBack, "BACK", 15, cscale[C_BACK], ccx[C_BACK], ccy[C_BACK]);
        pillAt(mStart, "START", 15, cscale[C_START], ccx[C_START], ccy[C_START]);
        pillAt(mGear, GEAR, 24, cscale[C_GEAR], ccx[C_GEAR], ccy[C_GEAR]);
        pillAt(mL3, "L3", 15, cscale[C_L3], ccx[C_L3], ccy[C_L3]);
        /* PHONE goes with the gear, on whichever side of it there is room. */
        float[] pw = pillSize("PHONE", 15, cscale[C_GEAR]);
        float px = mGear.right + 8 * dp + pw[0] / 2;
        if (px + pw[0] / 2 > getWidth()) px = mGear.left - 8 * dp - pw[0] / 2;
        pillAt(mPhonePill, "PHONE", 15, cscale[C_GEAR], px, mGear.centerY());
    }

    /* A pill's box: text at `size` dp times s, 16 dp either side, at least
     * 44 dp tall (the gear: square); placed with its right edge (alignRight)
     * or its left edge at x. */
    private void pill(RectF box, String t, float size, float s, float x, float top, boolean alignRight) {
        float[] wh = pillSize(t, size, s);
        if (alignRight) box.set(x - wh[0], top, x, top + wh[1]);
        else box.set(x, top, x + wh[0], top + wh[1]);
    }

    private void pillAt(RectF box, String t, float size, float s, float x, float y) {
        float[] wh = pillSize(t, size, s);
        box.set(x - wh[0] / 2, y - wh[1] / 2, x + wh[0] / 2, y + wh[1] / 2);
    }

    private float[] pillSize(String t, float size, float s) {
        mText.setTextSize(size * dp * s);
        /* Measured as drawn: the strips in bold, the gear in medium. */
        mText.setTypeface(t.equals(GEAR) ? Typeface.create("sans-serif-medium", Typeface.NORMAL)
                : Typeface.DEFAULT_BOLD);
        float h = Math.max((mText.descent() - mText.ascent()) + 14 * dp * s, 44 * dp * s);
        float w = mText.measureText(t) + 32 * dp * s;
        if (t.equals(GEAR)) w = h = Math.max(w, Math.max(h, 52 * dp * s));
        return new float[] { w, h };
    }

    /* The editor's toolbar, across the middle of the screen, every button a
     * finger's height; narrowed to fit a small screen. */
    private void tools() {
        float W = getWidth(), H = getHeight();
        float size = 16, gapX = 10 * dp;
        for (int pass = 0; pass < 3; pass++) {
            float total = 0;
            for (String t : TOOLS) total += pillSize(t, size, 1f)[0] + gapX;
            if (total - gapX <= W - mInL - mInR - 24 * dp) break;
            size *= 0.85f;
        }
        mToolText = size;
        float total = 0;
        float[] w = new float[TOOLS.length];
        float h = 0;
        for (int i = 0; i < TOOLS.length; i++) {
            float[] wh = pillSize(TOOLS[i], size, 1f);
            w[i] = wh[0];
            h = Math.max(h, Math.max(wh[1], 52 * dp));
            total += wh[0] + (i > 0 ? gapX : 0);
        }
        float x = (W - total) / 2, y = H * 0.5f - h / 2;
        for (int i = 0; i < TOOLS.length; i++) {
            mTool[i].set(x, y, x + w[i], y + h);
            x += w[i] + gapX;
        }
    }

    /* ---- drawing --------------------------------------------------------- */

    /* The Opacity setting: strengths are scaled against the 60% step
     * the artwork was tuned at; the default step is 25% (row 965:
     * the controls start much fainter; a saved choice still wins). */
    private float alpha(float a) {
        return Math.min(1f, a * OPACITY[mOpacity] / 0.6f);
    }

    @Override
    protected void onDraw(Canvas c) {
        if (mMenu) return;
        if (mEdit) {
            drawEditor(c);
            return;
        }
        if (mControls) {
            for (int i = 0; i < COUNT; i++) {
                if (chide[OWNER[i]]) continue;
                drawButton(c, i, mHeld[i], false, 1f);
            }
            if (!chide[C_STICK]) {
                boolean on = mStickPtr >= 0 && mLeft.held();
                if (on || !(mFloat && mStickHide)) {
                    float sx = on ? mLeft.centreX() : mHomeX, sy = on ? mLeft.centreY() : mHomeY;
                    float kx = sx + (on ? mLeft.x() * mReach : 0), ky = sy + (on ? mLeft.y() * mReach : 0);
                    drawStick(c, sx, sy, kx, ky, mReach, on, false, 1f);
                }
            }
            if (mRight.held()) {
                /* The right stick shows only while a thumb is on it. */
                float rx = mRight.x() * mReach0, ry = mRight.y() * mReach0;
                float ox = mRightAtX - rx, oy = mRightAtY - ry;
                drawStick(c, ox, oy, mRightAtX, mRightAtY, mReach0, true, false, 1f);
            }
            if (!chide[C_BACK]) drawPill(c, mBack, "BACK", 15 * cscale[C_BACK], (mPills & KB_BACK) != 0, false, 1f);
            if (!chide[C_START]) drawPill(c, mStart, "START", 15 * cscale[C_START], (mPills & KB_START) != 0, false, 1f);
            if (!chide[C_L3]) drawPill(c, mL3, "L3", 15 * cscale[C_L3], (mPills & KB_L3) != 0, false, 1f);
        }
        drawPill(c, mGear, GEAR, 24 * cscale[C_GEAR], mGearDown, false, 1f);
        if (mControls && mPhone != 0) drawPill(c, mPhonePill, "PHONE", 15 * cscale[C_GEAR], mPhoneDown, false, 1f);
    }

    /* A colour at the Opacity setting's strength (dim: the editor's
     *  faint for a hidden control). */
    private int fade(int color, float a) {
        float k = Math.max(0f, Math.min(1f, alpha(a)));
        return Color.argb(Math.round(Color.alpha(color) * k),
                Color.red(color), Color.green(color), Color.blue(color));
    }

    /* A button as the look draws it: a charcoal disc with an ink keyline
     * (a reel's plate), yellow while held, lettered in the kit's leaning
     * block capitals -- white, or ink on the yellow. */
    private void disc(Canvas c, float x, float y, float r, boolean held, boolean dashed, float dim) {
        mFill.setShader(null);
        mFill.setColor(fade(INK, 0.45f * dim));
        c.drawCircle(x, y + 2.5f * dp, r, mFill);
        if (mDiscShader == null || mDiscR != r || mDiscY != y || mDiscHeld != held) {
            mDiscShader = new LinearGradient(0, y - r, 0, y + r,
                    held ? YEL_T : PLATE_T, held ? YEL_B : PLATE_B, Shader.TileMode.CLAMP);
            mDiscR = r;
            mDiscY = y;
            mDiscHeld = held;
        }
        mFill.setShader(mDiscShader);
        mFill.setColor(fade(Color.WHITE, dim * (dashed ? 0.4f : 1f)));
        c.drawCircle(x, y, r, mFill);
        mFill.setShader(null);
        mLine.setColor(fade(INK, 0.95f * dim));
        mLine.setStrokeWidth(2.5f * dp);
        mLine.setPathEffect(dashed ? mDash : null);
        c.drawCircle(x, y, r - 1.2f * dp, mLine);
        mLine.setPathEffect(null);
    }

    private void drawButton(Canvas c, int i, boolean held, boolean dashed, float dim) {
        disc(c, cx[i], cy[i], rad[i], held, dashed, dim);
        mText.setTypeface(Typeface.DEFAULT_BOLD);
        mText.setTextSkewX(-0.22f);
        /* A word is lettered small enough to sit inside the disc: BLACK,
         * the wider, is 3.14 em in bold Roboto, so at 0.42 of the radius
         * its corners reach 0.68 of it (0.36, 0.2.9's, left a phone's
         * small buttons about 9 dp letters). */
        mText.setTextSize(rad[i] * (LABEL[i].length() > 1 ? 0.42f : 0.78f));
        mText.setColor(fade(held ? INK : PAPER, dim * (dashed ? 0.45f : 1f)));
        c.drawText(LABEL[i], cx[i], cy[i] - (mText.descent() + mText.ascent()) / 2, mText);
        mText.setTextSkewX(0f);
    }

    /* The stick as the look draws it: a charcoal base disc, and for a
     * knob the tape reel -- a white flange with an ink keyline and a
     * cyan hub, its three holes round the hub. */
    private void drawStick(Canvas c, float sx, float sy, float kx, float ky, float reach,
                           boolean active, boolean dashed, float dim) {
        disc(c, sx, sy, reach, false, dashed, dim * 0.9f);
        float kr = reach * 0.42f;
        mFill.setShader(null);
        mFill.setColor(fade(INK, 0.4f * dim));
        c.drawCircle(kx, ky + 2 * dp, kr, mFill);
        mFill.setColor(fade(PAPER, dim * (dashed ? 0.4f : 1f)));
        c.drawCircle(kx, ky, kr, mFill);
        mLine.setColor(fade(INK, 0.95f * dim));
        mLine.setStrokeWidth(2.5f * dp);
        mLine.setPathEffect(dashed ? mDash : null);
        c.drawCircle(kx, ky, kr - 1.2f * dp, mLine);
        mLine.setPathEffect(null);
        mFill.setShader(new LinearGradient(0, ky - kr * 0.52f, 0, ky + kr * 0.52f,
                CYA_T, CYA_B, Shader.TileMode.CLAMP));
        mFill.setColor(fade(Color.WHITE, dim));
        c.drawCircle(kx, ky, kr * 0.52f, mFill);
        mFill.setShader(null);
        mLine.setStrokeWidth(2 * dp);
        c.drawCircle(kx, ky, kr * 0.52f - 1 * dp, mLine);
        mFill.setColor(fade(INK, (active ? 0.9f : 0.6f) * dim));
        for (int h = 0; h < 3; h++) {
            double a = Math.toRadians(90 + h * 120);
            c.drawCircle(kx + (float) Math.cos(a) * kr * 0.76f,
                    ky - (float) Math.sin(a) * kr * 0.76f, kr * 0.1f, mFill);
        }
        c.drawCircle(kx, ky, kr * 0.13f, mFill);
    }

    /* The editor: every control, hidden ones faint and dashed, the picked
     * one ringed, a line on what to do, and the toolbar. */
    private void drawEditor(Canvas c) {
        float W = getWidth();
        c.drawColor(Color.argb(90, 0, 0, 0));
        for (int i = 0; i < COUNT; i++) {
            boolean hid = chide[OWNER[i]];
            drawButton(c, i, false, hid, hid ? 0.55f : 1f);
        }
        boolean sh = chide[C_STICK];
        drawStick(c, mHomeX, mHomeY, mHomeX, mHomeY, mReach, false, sh, sh ? 0.55f : 1f);
        drawPill(c, mBack, "BACK", 15 * cscale[C_BACK], false, chide[C_BACK], 1f);
        drawPill(c, mStart, "START", 15 * cscale[C_START], false, chide[C_START], 1f);
        drawPill(c, mL3, "L3", 15 * cscale[C_L3], false, chide[C_L3], 1f);
        drawPill(c, mGear, GEAR, 24 * cscale[C_GEAR], false, false, 1f);
        if (mSel >= 0) {
            RectF b = bounds(mSel);
            mLine.setPathEffect(null);
            mLine.setColor(YEL_T);
            mLine.setStrokeWidth(3 * dp);
            c.drawRoundRect(b, 12 * dp, 12 * dp, mLine);
        }
        /* What to do, over the toolbar. */
        String say = mSel < 0 ? "Tap a control to pick it, or drag it to move it."
                : "Drag to move it. Pinch, or Smaller and Bigger, to size it.";
        mText.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        mText.setTextSize(15 * dp);
        float ty = mTool[0].top - 14 * dp;
        float tw = mText.measureText(say) + 28 * dp;
        mFill.setColor(Color.argb(170, 20, 20, 20));
        c.drawRoundRect(new RectF(W / 2 - tw / 2, ty - 24 * dp, W / 2 + tw / 2, ty + 10 * dp), 14 * dp, 14 * dp, mFill);
        mText.setColor(white(0.95f));
        c.drawText(say, W / 2, ty, mText);
        for (int i = 0; i < TOOLS.length; i++) {
            boolean off = mSel < 0 && i <= T_HIDE || i == T_HIDE && mSel == C_GEAR;
            drawPill(c, mTool[i], TOOLS[i], mToolText, mToolDown == i, false, off ? 0.35f : 1f);
        }
    }

    /* Around a control, for the picked ring. */
    private RectF bounds(int ctl) {
        RectF b = new RectF();
        switch (ctl) {
        case C_STICK:
            b.set(mHomeX - mReach, mHomeY - mReach, mHomeX + mReach, mHomeY + mReach);
            break;
        case C_BACK: b.set(mBack); break;
        case C_START: b.set(mStart); break;
        case C_L3: b.set(mL3); break;
        case C_GEAR: b.set(mGear); break;
        default: {
            boolean first = true;
            for (int i = 0; i < COUNT; i++) {
                if (OWNER[i] != ctl) continue;
                RectF one = new RectF(cx[i] - rad[i], cy[i] - rad[i], cx[i] + rad[i], cy[i] + rad[i]);
                if (first) b.set(one); else b.union(one);
                first = false;
            }
            break;
        }
        }
        b.inset(-6 * dp, -6 * dp);
        return b;
    }

    private static int white(float a) {
        return Color.argb(Math.round(Math.max(0f, Math.min(1f, a)) * 255), 255, 255, 255);
    }

    /* BACK and START as the look draws them: black strips, leaning, no
     * keyline, kit lettering; yellow with ink lettering while held. The
     * gear is a small charcoal plate with its keyline. The editor's
     * toolbar takes the same strips. */
    private void drawPill(Canvas c, RectF box, String s, float size, boolean down, boolean dashed, float dim) {
        float k = mEdit ? 1f : OPACITY[mOpacity] / 0.6f;
        if (s.equals(GEAR)) {
            float rr = 8 * dp;
            mFill.setShader(null);
            mFill.setColor(fade(INK, 0.4f * dim));
            RectF sh = new RectF(box);
            sh.offset(0, 2 * dp);
            c.drawRoundRect(sh, rr, rr, mFill);
            mFill.setShader(new LinearGradient(0, box.top, 0, box.bottom,
                    PLATE_T, PLATE_B, Shader.TileMode.CLAMP));
            mFill.setColor(fade(Color.WHITE, dim));
            c.drawRoundRect(box, rr, rr, mFill);
            mFill.setShader(null);
            mLine.setColor(fade(INK, 0.95f * dim));
            mLine.setStrokeWidth(2 * dp);
            c.drawRoundRect(box, rr, rr, mLine);
            mText.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
            mText.setTextSize(size * dp);
            mText.setColor(fade(down ? YEL_T : PAPER, dim * Math.min(1f, k)));
            c.drawText(s, box.centerX(), box.centerY() - (mText.descent() + mText.ascent()) / 2, mText);
            return;
        }
        float lean = box.height() * 0.22f;
        Path p = new Path();
        p.moveTo(box.left + lean, box.top);
        p.lineTo(box.right, box.top);
        p.lineTo(box.right - lean, box.bottom);
        p.lineTo(box.left, box.bottom);
        p.close();
        mFill.setShader(down ? new LinearGradient(0, box.top, 0, box.bottom,
                YEL_T, YEL_B, Shader.TileMode.CLAMP) : null);
        mFill.setColor(down ? fade(Color.WHITE, dim)
                : Color.argb(Math.round(232 * Math.min(1f, k) * dim * (dashed ? 0.45f : 1f)), 10, 10, 14));
        c.drawPath(p, mFill);
        mFill.setShader(null);
        if (dashed) {
            mLine.setColor(white(0.4f * dim));
            mLine.setStrokeWidth(1.5f * dp);
            mLine.setPathEffect(mDash);
            c.drawPath(p, mLine);
            mLine.setPathEffect(null);
        }
        mText.setTypeface(Typeface.DEFAULT_BOLD);
        mText.setTextSkewX(-0.22f);
        mText.setTextSize(size * dp);
        mText.setColor(fade(down ? INK : PAPER, dim * Math.min(1f, k) * (dashed ? 0.45f : 1f)));
        c.drawText(s, box.centerX(), box.centerY() - (mText.descent() + mText.ascent()) / 2, mText);
        mText.setTextSkewX(0f);
    }

    /* ---- touches --------------------------------------------------------- */

    private int buttonAt(float x, float y) {
        int best = -1;
        double bd = 1e9;
        for (int i = 0; i < COUNT; i++) {
            if (chide[OWNER[i]]) continue;
            double d = Math.hypot(x - cx[i], y - cy[i]);
            if (d < rad[i] * HIT_GROW && d < bd) { bd = d; best = i; }
        }
        return best;
    }

    private static boolean near(RectF r, float x, float y, float m) {
        return x >= r.left - m && x <= r.right + m && y >= r.top - m && y <= r.bottom + m;
    }

    private int slotOf(int id) {
        for (int i = 0; i < MAXP; i++) if (mPtr[i] == id) return i;
        return -1;
    }

    private void buzz() {
        if (mVibrate) performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
    }

    /* Which half the stick is on (the camera has the other). */
    private boolean stickLeft() {
        return mHomeX < getWidth() * 0.5f;
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        int act = e.getActionMasked();
        if (mEdit) return editTouch(e, act);
        if (mMenu) return menuTouch(e, act);
        boolean used = true;
        switch (act) {
        case MotionEvent.ACTION_DOWN:
        case MotionEvent.ACTION_POINTER_DOWN: {
            int i = e.getActionIndex();
            used = down(e.getPointerId(i), e.getX(i), e.getY(i));
            if (act == MotionEvent.ACTION_DOWN && !mControls && !used) return false;
            break;
        }
        case MotionEvent.ACTION_MOVE:
            for (int i = 0; i < e.getPointerCount(); i++) move(e.getPointerId(i), e.getX(i), e.getY(i));
            break;
        case MotionEvent.ACTION_UP:
        case MotionEvent.ACTION_POINTER_UP: {
            int i = e.getActionIndex();
            up(e.getPointerId(i), e.getX(i), e.getY(i), true);
            break;
        }
        case MotionEvent.ACTION_CANCEL:
            for (int i = 0; i < MAXP; i++) if (mPtr[i] >= 0) up(mPtr[i], 0, 0, false);
            break;
        default:
            break;
        }
        publish();
        return true;
    }

    /* With the menu open: the first finger is the menu's pointer (a second
     * one is ignored until it lifts). */
    private boolean menuTouch(MotionEvent e, int act) {
        float w = Math.max(1, getWidth()), h = Math.max(1, getHeight());
        switch (act) {
        case MotionEvent.ACTION_DOWN:
            mMenuPtr = e.getPointerId(0);
            JsrfActivity.nativeMenuTouch(e.getX() / w, e.getY() / h, true);
            return true;
        case MotionEvent.ACTION_MOVE: {
            int i = mMenuPtr < 0 ? -1 : e.findPointerIndex(mMenuPtr);
            if (i >= 0) JsrfActivity.nativeMenuTouch(e.getX(i) / w, e.getY(i) / h, true);
            return true;
        }
        case MotionEvent.ACTION_UP:
        case MotionEvent.ACTION_POINTER_UP: {
            int i = e.getActionIndex();
            if (e.getPointerId(i) == mMenuPtr) {
                JsrfActivity.nativeMenuTouch(e.getX(i) / w, e.getY(i) / h, false);
                mMenuPtr = -1;
            }
            return true;
        }
        case MotionEvent.ACTION_CANCEL:
            if (mMenuPtr >= 0) JsrfActivity.nativeMenuTouch(0f, 0f, false);
            mMenuPtr = -1;
            return true;
        default:
            return true;
        }
    }

    /* The editor: a toolbar button, or a control to pick and drag; a second
     * finger on the screen while one drags pinches the control's size. */
    private boolean editTouch(MotionEvent e, int act) {
        switch (act) {
        case MotionEvent.ACTION_DOWN:
        case MotionEvent.ACTION_POINTER_DOWN: {
            int i = e.getActionIndex();
            int id = e.getPointerId(i);
            float x = e.getX(i), y = e.getY(i);
            if (act == MotionEvent.ACTION_POINTER_DOWN) {
                if (mDragPtr >= 0 && mPinchPtr < 0 && mSel >= 0) {
                    int j = e.findPointerIndex(mDragPtr);
                    if (j >= 0) {
                        mPinchPtr = id;
                        mPinchD0 = Math.max(1f, (float) Math.hypot(x - e.getX(j), y - e.getY(j)));
                        mPinchS0 = cscale[mSel];
                    }
                }
                return true;
            }
            for (int t = 0; t < TOOLS.length; t++) {
                if (near(mTool[t], x, y, 6 * dp)) {
                    mToolDown = t;
                    invalidate();
                    return true;
                }
            }
            int ctl = controlAt(x, y);
            mSel = ctl;
            if (ctl >= 0) {
                mDragPtr = id;
                mGrabDX = ccx[ctl] - x;
                mGrabDY = ccy[ctl] - y;
                buzz();
            }
            invalidate();
            return true;
        }
        case MotionEvent.ACTION_MOVE: {
            if (mSel < 0 || mDragPtr < 0) return true;
            int j = e.findPointerIndex(mDragPtr);
            if (j < 0) return true;
            float x = e.getX(j), y = e.getY(j);
            if (mPinchPtr >= 0) {
                int k = e.findPointerIndex(mPinchPtr);
                if (k >= 0) {
                    float d = (float) Math.hypot(e.getX(k) - x, e.getY(k) - y);
                    cscale[mSel] = TouchLayout.clampScale(mPinchS0 * d / mPinchD0);
                }
            } else {
                ccx[mSel] = Math.max(0, Math.min(getWidth(), x + mGrabDX));
                ccy[mSel] = Math.max(0, Math.min(getHeight(), y + mGrabDY));
            }
            members();
            invalidate();
            return true;
        }
        case MotionEvent.ACTION_UP:
        case MotionEvent.ACTION_POINTER_UP: {
            int i = e.getActionIndex();
            int id = e.getPointerId(i);
            if (mToolDown >= 0 && act == MotionEvent.ACTION_UP) {
                int t = mToolDown;
                mToolDown = -1;
                if (near(mTool[t], e.getX(i), e.getY(i), 16 * dp)) tool(t);
                invalidate();
                return true;
            }
            if (id == mPinchPtr || id == mDragPtr) {
                if (mSel >= 0) saveControl(mSel);
                /* The finger left holds on where it is, without a jump. */
                if (id == mDragPtr && mPinchPtr >= 0) {
                    int k = e.findPointerIndex(mPinchPtr);
                    mDragPtr = mPinchPtr;
                    if (k >= 0 && mSel >= 0) {
                        mGrabDX = ccx[mSel] - e.getX(k);
                        mGrabDY = ccy[mSel] - e.getY(k);
                    }
                } else if (id == mPinchPtr) {
                    int k = e.findPointerIndex(mDragPtr);
                    if (k >= 0 && mSel >= 0) {
                        mGrabDX = ccx[mSel] - e.getX(k);
                        mGrabDY = ccy[mSel] - e.getY(k);
                    }
                } else {
                    mDragPtr = -1;
                }
                mPinchPtr = -1;
                if (act == MotionEvent.ACTION_UP) mDragPtr = -1;
            }
            invalidate();
            return true;
        }
        case MotionEvent.ACTION_CANCEL:
            if (mSel >= 0 && mDragPtr >= 0) saveControl(mSel);
            mDragPtr = mPinchPtr = mToolDown = -1;
            invalidate();
            return true;
        default:
            return true;
        }
    }

    private void tool(int t) {
        switch (t) {
        case T_SMALLER:
        case T_BIGGER:
            if (mSel < 0) return;
            cscale[mSel] = TouchLayout.step(cscale[mSel], t == T_BIGGER);
            members();
            saveControl(mSel);
            break;
        case T_HIDE:
            if (mSel < 0 || mSel == C_GEAR) return;
            chide[mSel] = !chide[mSel];
            saveHidden(mSel);
            break;
        case T_RESET:
            resetLayout();
            break;
        case T_DONE:
        default:
            mEdit = false;
            mSel = -1;
            mDragPtr = mPinchPtr = mToolDown = -1;
            reset();
            place();
            break;
        }
        invalidate();
    }

    /* The control under a finger in the editor, hidden ones too. */
    private int controlAt(float x, float y) {
        if (near(mGear, x, y, 6 * dp)) return C_GEAR;
        if (near(mBack, x, y, 6 * dp)) return C_BACK;
        if (near(mStart, x, y, 6 * dp)) return C_START;
        if (near(mL3, x, y, 6 * dp)) return C_L3;
        int best = -1;
        double bd = 1e9;
        for (int i = 0; i < COUNT; i++) {
            double d = Math.hypot(x - cx[i], y - cy[i]);
            if (d < rad[i] * HIT_GROW && d < bd) { bd = d; best = OWNER[i]; }
        }
        if (best >= 0) return best;
        if (Math.hypot(x - mHomeX, y - mHomeY) < mReach) return C_STICK;
        return -1;
    }

    private boolean down(int id, float x, float y) {
        int slot = -1, on;
        for (int i = 0; i < MAXP; i++) if (mPtr[i] < 0) { slot = i; break; }
        if (slot < 0) return false;
        float m = 8 * dp;
        float W = getWidth(), H = getHeight();
        boolean leftHalf = x < W * 0.5f, stickHalf = leftHalf == stickLeft();
        if (near(mGear, x, y, m)) {
            on = P_GEAR;
            mGearDown = true;
        } else if (!mControls) {
            return false;
        } else if (mPhone != 0 && near(mPhonePill, x, y, m)) {
            on = P_PHONE;
            mPhoneDown = true;
            buzz();
        } else if (mPhone == 2 && mPhoneBox.contains(x, y) && buttonAt(x, y) < 0) {
            /* On the phone: its own finger. A second one there does nothing. */
            on = PHONE;
            if (mPhonePtr < 0) {
                mPhonePtr = id;
                phoneTouch(x, y, 0);
            }
        } else if (!chide[C_START] && near(mStart, x, y, m)) {
            on = P_START;
            pillDown(KB_START, 1);
            buzz();
        } else if (!chide[C_BACK] && near(mBack, x, y, m)) {
            on = P_BACK;
            pillDown(KB_BACK, 0);
            buzz();
        } else if (!chide[C_L3] && near(mL3, x, y, m)) {
            /* The stick's click (TouchClick): a pill of its own beside
             * the stick, held the pills' way, the 0.1 s floor
             * included, so a quick tap still reads as a press. The
             * stick is tried after the buttons, so a finger here never
             * claims it, and steering never reaches this branch. */
            on = P_L3;
            pillDown(KB_L3, 2);
            buzz();
        } else if ((on = buttonAt(x, y)) >= 0) {
            buzz();
        } else if (mStickPtr < 0 && !chide[C_STICK] && stickHalf
                && (mFloat || Math.hypot(x - mHomeX, y - mHomeY) < mReach * HIT_GROW)) {
            /* The stick: floating, centred where the thumb lands on its
             * half; fixed, where it is drawn. */
            on = STICK;
            mStickPtr = id;
            mLeft.down(mHomeX, mHomeY, x, y, mReach * STICK_PUSH[mPush], mFloat, W, H);
        } else if (mLookPtr < 0 && camHere() && !stickHalf) {
            /* The camera: a drag turns it, a double tap puts it behind. */
            mLookPtr = id;
            if (mCamMode == CAM_STICK) {
                on = RSTICK;
                mRight.down(x, y, x, y, mReach0, true, W, H);
                mRightAtX = x;
                mRightAtY = y;
            } else {
                on = LOOK;
                mLook.setup(mLookSpeed, mInvX, mInvY, W, H, 12 * dp);
                if (mLook.down(x, y, SystemClock.uptimeMillis())) JsrfActivity.nativeTouchLook(0f, 0f, true);
            }
        } else {
            return false;
        }
        mPtr[slot] = id;
        mOn[slot] = on;
        return true;
    }

    private void move(int id, float x, float y) {
        int i = slotOf(id);
        if (i < 0) return;
        if (mOn[i] == PHONE) {
            if (id == mPhonePtr) phoneTouch(x, y, 1);
        } else if (mOn[i] == STICK) {
            mLeft.move(x, y);
        } else if (mOn[i] == LOOK) {
            float[] d = mLook.move(x, y);
            if (d[0] != 0f || d[1] != 0f) JsrfActivity.nativeTouchLook(d[0], d[1], false);
        } else if (mOn[i] == RSTICK) {
            mRight.move(x, y);
            mRightAtX = x;
            mRightAtY = y;
        } else if (mOn[i] == SLID || (mOn[i] >= 0 && mOn[i] < COUNT)) {
            /* Onto another button: that one is held. Off every button,
             * past the held one's own reach: let go, as a real pad's
             * button does when the thumb leaves it. */
            int k = buttonAt(x, y);
            if (k >= 0) {
                if (k != mOn[i]) buzz();
                mOn[i] = k;
            } else if (mOn[i] != SLID && Math.hypot(x - cx[mOn[i]], y - cy[mOn[i]]) > rad[mOn[i]] * 1.5) {
                mOn[i] = SLID;
            }
        }
    }

    private void up(int id, float x, float y, boolean lifted) {
        int i = slotOf(id);
        if (i < 0) return;
        switch (mOn[i]) {
        case STICK:
            mStickPtr = -1;
            mLeft.up();
            break;
        case LOOK:
            mLook.up(SystemClock.uptimeMillis());
            mLookPtr = -1;
            break;
        case RSTICK:
            mRight.up();
            mLookPtr = -1;
            JsrfActivity.nativeTouchRstick(0, 0, false);
            break;
        case P_START:
            pillUp(KB_START, 1);
            break;
        case P_BACK:
            pillUp(KB_BACK, 0);
            break;
        case P_L3:
            pillUp(KB_L3, 2);
            break;
        case PHONE:
            if (id == mPhonePtr) {
                phoneTouch(x, y, lifted ? 2 : 3);
                mPhonePtr = -1;
            }
            break;
        case P_PHONE:
            mPhoneDown = false;
            if (lifted && near(mPhonePill, x, y, 16 * dp)) JsrfActivity.nativePhoneButton();
            break;
        case P_GEAR:
            mGearDown = false;
            if (lifted && near(mGear, x, y, 16 * dp) && mListener != null) mListener.onSettings();
            break;
        default:
            break;
        }
        mPtr[i] = -1;
    }

    /* Start, Back and the stick click are held at least 0.1 s: a quick
     * tap can come and go between two reads of the pad. */
    private void pillDown(int bit, int k) {
        mPills |= bit;
        mPillDown[k] = SystemClock.uptimeMillis();
        mPillSeq[k]++;
    }

    private void pillUp(final int bit, final int k) {
        long held = SystemClock.uptimeMillis() - mPillDown[k];
        if (held >= 100) {
            mPills &= ~bit;
            return;
        }
        final int seq = mPillSeq[k];
        mUi.postDelayed(() -> {
            if (mPillSeq[k] == seq) {
                mPills &= ~bit;
                publish();
            }
        }, 100 - held);
    }

    /* What is held, out to the engine. */
    private void publish() {
        boolean[] held = new boolean[COUNT];
        int analog = 0, dpad = 0, sx = 0, sy = 0;
        for (int i = 0; i < MAXP; i++)
            if (mPtr[i] >= 0 && mOn[i] >= 0 && mOn[i] < COUNT) held[mOn[i]] = true;
        for (int i = 0; i < COUNT; i++) {
            mHeld[i] = held[i];
            if (held[i]) analog |= 1 << ANALOG[i];
        }
        boolean stick = mStickPtr >= 0 && mLeft.held();
        if (stick) {
            /* The push as the Stick settings shape it (dead zone, full
             * speed); the d-pad bits, for menus, from the thumb itself. */
            sx = Math.round(mLeft.gameX() * 32767);
            sy = Math.round(-mLeft.gameY() * 32767);  /* the pad's y is up */
            float dx = mLeft.x(), dy = mLeft.y();
            if (dx < -0.6f) dpad |= KB_LEFT;
            if (dx > 0.6f) dpad |= KB_RIGHT;
            if (dy < -0.6f) dpad |= KB_UP;
            if (dy > 0.6f) dpad |= KB_DOWN;
        }
        JsrfActivity.nativeTouch(mPills | dpad, analog, sx, sy, stick, mControls && !mEdit);
        if (mRight.held())
            JsrfActivity.nativeTouchRstick(Math.round(mRight.gameX() * 32767),
                    Math.round(-mRight.gameY() * 32767), true);   /* the pad's y is up */
        invalidate();
    }
}
