package io.github.eladerino.jsrfencore;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.Shader;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.view.View;
import android.widget.Button;
import android.widget.ProgressBar;

import java.util.Locale;

/**
 * The setup screen's parts in Encore's look, drawn with HudKit.
 *
 * Each is the ordinary Android view with only its drawing replaced, so
 * TalkBack, a keyboard and a controller's d-pad find the same buttons, words
 * and progress as before.
 */
final class SetupLook {
    private SetupLook() { }

    private static float dp(View v, float n) {
        return n * v.getResources().getDisplayMetrics().density;
    }

    /** The panel sentences are read on. */
    static Drawable window(float density) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(HudKit.WINDOW);
        d.setCornerRadius(4 * density);
        return d;
    }

    /** The menu's charcoal ground with its faint dots. */
    static final class Ground extends Drawable {
        private final float mDp;
        private final Paint mPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private Shader mShade;

        Ground(float density) {
            mDp = density;
        }

        @Override protected void onBoundsChange(Rect b) {
            mShade = new LinearGradient(0, b.top, 0, b.bottom, Color.rgb(34, 35, 44), Color.rgb(17, 17, 23),
                                        Shader.TileMode.CLAMP);
        }

        @Override public void draw(Canvas c) {
            Rect b = getBounds();
            mPaint.setColor(Color.BLACK);
            mPaint.setShader(mShade);
            c.drawRect(b, mPaint);
            mPaint.setShader(null);
            mPaint.setColor(Color.argb(9, 255, 255, 255));
            float step = 7 * mDp;
            int row = 0;
            for (float y = b.top; y < b.bottom; y += step, row++)
                for (float x = b.left + (row & 1) * step / 2; x < b.right; x += step)
                    c.drawCircle(x, y, 0.75f * mDp, mPaint);
        }

        @Override public void setAlpha(int a) { }
        @Override public void setColorFilter(ColorFilter f) { }
        @Override public int getOpacity() { return PixelFormat.OPAQUE; }
    }

    /** JSRF ENCORE over a sprayed cyan line. */
    static final class Title extends View {
        private final HudKit mKit = new HudKit();

        Title(Context c) {
            super(c);
            setContentDescription("JSRF Encore");
            if (android.os.Build.VERSION.SDK_INT >= 28) setAccessibilityHeading(true);
        }

        @Override protected void onMeasure(int w, int h) {
            setMeasuredDimension(MeasureSpec.getSize(w), Math.round(dp(this, 44)));
        }

        @Override protected void onDraw(Canvas c) {
            float d = dp(this, 1), z = 21 * d, w = getWidth();
            mKit.text(c, "JSRF", 2 * d, 3 * d, z, HudKit.WHITE);
            mKit.text(c, "ENCORE", 2 * d + HudKit.width("JSRF", z) + z * 0.66f, 3 * d, z, HudKit.YEL_T);
            float y = 34 * d, u = 0.6f * d;
            mKit.spray(c, d, w - 3 * d, y, y + 3 * d, w - 3 * d, u, 13, HudKit.CYAN_T, HudKit.CYAN_B);
            float[] at = { 0.13f, 0.5f, 0.8f }, len = { 5, 7, 4 };
            for (int i = 0; i < at.length; i++)
                mKit.drip(c, w * at[i], y + 2 * d, len[i] * d, 1.1f * d, HudKit.CYAN_B);
        }
    }

    /** A button as the menu's cut tab: yellow for the main choice, charcoal for the other. */
    static final class Tab extends Button {
        private final HudKit mKit = new HudKit();
        private final boolean mMain;

        Tab(Context c, String words, boolean main) {
            super(c);
            mMain = main;
            setText(words);
            setBackground(null);
            setPadding(0, 0, 0, 0);
            setStateListAnimator(null);
            setMinHeight(Math.round(dp(this, 52)));
        }

        /* One line of kit letters, set to fit, so the text's own height
         * (which wraps on a narrow phone) has no say. */
        @Override protected void onMeasure(int w, int h) {
            setMeasuredDimension(MeasureSpec.getSize(w), getMinHeight());
        }

        @Override protected void onDraw(Canvas c) {
            float d = dp(this, 1), m = 4 * d, w = getWidth() - 2 * m, h = getHeight() - 2 * m;
            String s = getText().toString().toUpperCase(Locale.ROOT);
            if (!isEnabled()) c.saveLayerAlpha(0, 0, getWidth(), getHeight(), 100);
            else c.save();
            if (isPressed()) c.translate(0, 2 * d);
            mKit.tab(c, m, m, w, h, mMain, isFocused() ? HudKit.WHITE : HudKit.INK);
            float size = HudKit.fit(s, 12 * getResources().getDisplayMetrics().scaledDensity, w - 28 * d);
            mKit.labelMid(c, s, getWidth() / 2f, getHeight() / 2f, Math.min(size, h * 0.4f),
                          mMain ? HudKit.INK : HudKit.WHITE);
            c.restore();
        }

        /* Pressed and focused are drawn above, so a change of either needs a redraw. */
        @Override protected void drawableStateChanged() {
            super.drawableStateChanged();
            invalidate();
        }
    }

    /** How far the unpacking is: yellow paint filling a dark bar. */
    static final class Bar extends ProgressBar {
        private final HudKit mKit = new HudKit();

        Bar(Context c) {
            super(c, null, android.R.attr.progressBarStyleHorizontal);
        }

        @Override protected void onMeasure(int w, int h) {
            setMeasuredDimension(MeasureSpec.getSize(w), Math.round(dp(this, 30)));
        }

        @Override protected void onDraw(Canvas c) {
            float d = dp(this, 1), x0 = 4 * d, x1 = getWidth() - 8 * d, y0 = 10 * d, y1 = 22 * d;
            mKit.spray(c, x0, x1, y0, y1, x1, d, 5, HudKit.PRIMER, HudKit.PRIMER);
            float f = getMax() > 0 ? (float) getProgress() / getMax() : 0;
            mKit.spray(c, x0, x1, y0, y1, x0 + (x1 - x0) * f, d, 9, HudKit.YEL_T, HudKit.YEL_B);
        }
    }
}
