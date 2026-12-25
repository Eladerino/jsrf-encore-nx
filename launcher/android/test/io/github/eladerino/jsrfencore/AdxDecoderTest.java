package io.github.eladerino.jsrfencore;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;

import static org.junit.Assert.*;

public class AdxDecoderTest {
    @Rule public TemporaryFolder tmp = new TemporaryFolder();

    /** One channel, 500 Hz cutoff at 44.1 kHz, two frames written by hand. */
    private File file(int flags, int type) throws Exception {
        byte[] b = new byte[36 + 18 * 3];
        b[0] = (byte) 0x80; b[3] = 0x20; b[4] = (byte) type; b[5] = 18; b[6] = 4; b[7] = 1;
        b[10] = (byte) 0xAC; b[11] = 0x44; b[15] = 40; b[16] = 1; b[17] = (byte) 0xF4; b[18] = 4; b[19] = (byte) flags;
        b[36] = 0; b[37] = 99;                /* scale 100 */
        b[38] = 0x10;                         /* +1, then nothing: the predictor's own tail */
        b[54] = 0; b[55] = 99; b[56] = (byte) 0xF0;   /* -1 */
        b[72] = (byte) 0x80; b[73] = 1;
        File f = tmp.newFile();
        Files.write(f.toPath(), b);
        return f;
    }

    @Test
    public void framesAreDecodedByTheFormatsRule() throws Exception {
        try (AdxDecoder d = new AdxDecoder(file(0, 3))) {
            assertEquals(1, d.channels);
            assertEquals(44100, d.rate);
            assertEquals(32, d.perFrame());
            short[] s = new short[32];
            assertEquals(32, d.frame(s));
            /* weights 7334 and -3283 of 4096 at this cutoff */
            assertEquals(100, s[0]);
            assertEquals(100 * 7334 >> 12, s[1]);
            assertEquals((s[1] * 7334 - 100 * 3283) >> 12, s[2]);
            int p1 = s[31], p2 = s[30];
            assertEquals(8, d.frame(s));      /* 40 samples in all */
            assertEquals(-100 + ((p1 * 7334 - p2 * 3283) >> 12), s[0]);
            assertEquals(0, d.frame(s));
        }
    }

    @Test
    public void whatItCannotPlayIsRefused() throws Exception {
        for (File f : new File[] { file(8, 3), file(0, 4) }) {
            try { new AdxDecoder(f).close(); fail("taken"); } catch (IOException expected) { /* said by the caller */ }
        }
    }
}
