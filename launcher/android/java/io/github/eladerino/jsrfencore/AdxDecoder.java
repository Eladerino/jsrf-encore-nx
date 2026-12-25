package io.github.eladerino.jsrfencore;

import java.io.Closeable;
import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;

/**
 * Plays an .adx back as plain sound, so a song can be heard while it is
 * being named: a pack's file names say nothing of what is in them. CRI's
 * standard ADPCM (encoding 3), which is what the game and every ADX tool
 * for it uses. Written from the format's public description; the game's own
 * playback never goes through here. Plain Java, no Android (AdxDecoderTest).
 */
final class AdxDecoder implements Closeable {
    final int channels, rate;
    final long samples;
    private final RandomAccessFile mFile;
    private final int mBlock, mPerBlock, mStart;
    private final int mC1, mC2;
    private final int[] mP1, mP2;
    private final byte[] mFrame;
    private long mAt;

    AdxDecoder(File f) throws IOException {
        mFile = new RandomAccessFile(f, "r");
        try {
            byte[] h = new byte[32];
            mFile.readFully(h);
            if (!CustomTracks.isAdx(h, 32) || h[4] != 3 || h[6] != 4 || (h[5] & 0xFF) < 3)
                throw new IOException("this ADX cannot be played here");
            if (h[19] != 0) throw new IOException("this ADX is encrypted");
            mStart = ((h[2] & 0xFF) << 8 | h[3] & 0xFF) + 4;
            mBlock = h[5] & 0xFF;
            mPerBlock = (mBlock - 2) * 2;
            channels = h[7];
            rate = (h[8] & 0xFF) << 24 | (h[9] & 0xFF) << 16 | (h[10] & 0xFF) << 8 | h[11] & 0xFF;
            samples = ((h[12] & 0xFFL) << 24) | (h[13] & 0xFF) << 16 | (h[14] & 0xFF) << 8 | h[15] & 0xFF;
            /* the predictor's two weights, from the header's cutoff */
            double a = Math.sqrt(2) - Math.cos(2 * Math.PI * ((h[16] & 0xFF) << 8 | h[17] & 0xFF) / rate);
            double b = Math.sqrt(2) - 1;
            double c = (a - Math.sqrt((a + b) * (a - b))) / b;
            mC1 = (int) Math.floor(c * 2 * 4096 + 0.5);
            mC2 = (int) Math.floor(-(c * c) * 4096 + 0.5);
            mP1 = new int[channels];
            mP2 = new int[channels];
            mFrame = new byte[mBlock * channels];
            mFile.seek(mStart);
        } catch (IOException | RuntimeException e) {
            mFile.close();
            throw e;
        }
    }

    /** Samples of each channel in one frame(): size read()'s array for
     *  this times channels. */
    int perFrame() { return mPerBlock; }

    /** Starts from about this many seconds in: the past two samples are
     *  forgotten, which is over in a few hundredths of a second. */
    void seek(int seconds) throws IOException {
        long frame = Math.min((long) seconds * rate, Math.max(0, samples - 1)) / mPerBlock;
        mFile.seek(mStart + frame * mFrame.length);
        mAt = frame * mPerBlock;
        java.util.Arrays.fill(mP1, 0);
        java.util.Arrays.fill(mP2, 0);
    }

    /** The next frame as interleaved 16-bit samples: how many of each
     *  channel, 0 at the end. */
    int frame(short[] out) throws IOException {
        if (mAt >= samples) return 0;
        int got = 0;
        while (got < mFrame.length) {
            int n = mFile.read(mFrame, got, mFrame.length - got);
            if (n < 0) return 0;
            got += n;
        }
        for (int ch = 0; ch < channels; ch++) {
            int o = ch * mBlock, k = ch;
            int scale = ((mFrame[o] & 0xFF) << 8 | mFrame[o + 1] & 0xFF);
            if ((scale & 0x8000) != 0) return 0;      /* the end mark */
            scale += 1;
            int s1 = mP1[ch], s2 = mP2[ch];
            for (int i = 0; i < mPerBlock; i++, k += channels) {
                int b = mFrame[o + 2 + (i >> 1)];
                int d = (i & 1) == 0 ? b >> 4 : (b << 28) >> 28;
                int s = d * scale + ((mC1 * s1 + mC2 * s2) >> 12);
                if (s > 32767) s = 32767;
                if (s < -32768) s = -32768;
                out[k] = (short) s;
                s2 = s1;
                s1 = s;
            }
            mP1[ch] = s1;
            mP2[ch] = s2;
        }
        int n = (int) Math.min(mPerBlock, samples - mAt);
        mAt += n;
        return n;
    }

    @Override public void close() throws IOException { mFile.close(); }
}
