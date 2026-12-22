package io.github.eladerino.jsrfencore;

import org.junit.Test;

import java.util.ArrayList;
import java.util.List;

import static org.junit.Assert.*;

public class HudLettersTest {
    private static List<float[]> shapes(String s, float pen) {
        final List<float[]> out = new ArrayList<>();
        HudLetters.outline(s, pen, out::add);
        return out;
    }

    /* Twice the signed area: which way round a shape turns. */
    private static float turn(float[] p) {
        float a = 0;
        for (int i = 0; i < p.length; i += 2) {
            int j = (i + 2) % p.length;
            a += p[i] * p[j + 1] - p[j] * p[i + 1];
        }
        return a;
    }

    @Test
    public void everyShapeTurnsTheSameWay() {
        for (float[] p : shapes("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ox/-.,:!'()&?", 0.23f))
            assertTrue(turn(p) > 0);
    }

    @Test
    public void aWordStaysInItsBox() {
        final float pen = 0.21f, m = 0.12f;
        for (String s : new String[] { "BLACK", "START", "HIDE / SHOW", "11" }) {
            float w = HudLetters.width(s) + HudLetters.LEAN;
            for (float[] p : shapes(s, pen))
                for (int i = 0; i < p.length; i += 2) {
                    assertTrue(s, p[i] > -m && p[i] < w + m);
                    assertTrue(s, p[i + 1] > -m && p[i + 1] < 1 + m);
                }
        }
    }

    @Test
    public void nothingToDrawForASpace() {
        assertTrue(shapes("  ", 0.2f).isEmpty());
        assertEquals(0, HudLetters.width(""), 0);
        assertEquals(4f / 6, HudLetters.width("A"), 0.0001f);
    }
}
