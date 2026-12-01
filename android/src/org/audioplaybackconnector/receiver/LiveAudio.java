package org.audioplaybackconnector.receiver;

import java.io.IOException;

final class LiveAudio {
    static final int RATE = 24000;
    static final int FRAMES = RATE / 100;
    static final int BLOCK_BYTES = 6 + FRAMES - 1;
    private static final int[] STEP = {
        7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,
        60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,
        337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,
        1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,
        5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,
        16818,18500,20350,22385,24623,27086,29794,32767
    };
    private static final int[] INDEX_CHANGE = {-1,-1,-1,-1,2,4,6,8};

    static void decode(byte[] block, short[] pcm) throws IOException {
        for (int ch = 0; ch < 2; ++ch) {
            int base = ch * 3;
            int sample = (short)((block[base] & 255) | (block[base + 1] << 8));
            int index = block[base + 2] & 255;
            if (index >= STEP.length) throw new IOException("Invalid ADPCM block");
            pcm[ch] = (short)sample;
            for (int frame = 1; frame < FRAMES; ++frame) {
                int code = (block[5 + frame] >> (ch == 0 ? 4 : 0)) & 15;
                sample = advance(sample, index, code);
                index = Math.max(0, Math.min(88, index + INDEX_CHANGE[code & 7]));
                pcm[2 * frame + ch] = (short)sample;
            }
        }
    }

    private static int advance(int sample, int index, int code) {
        int step = STEP[index];
        int delta = (step >> 3) + ((code & 4) != 0 ? step : 0)
            + ((code & 2) != 0 ? step >> 1 : 0) + ((code & 1) != 0 ? step >> 2 : 0);
        return Math.max(-32768, Math.min(32767, sample + ((code & 8) != 0 ? -delta : delta)));
    }

    // Expand independent 12 kHz mono packets into the same 24 kHz stereo output track.
    static void decodeHeadphones(byte[] block, short[] pcm) throws IOException {
        int sample = (short)((block[0] & 255) | (block[1] << 8));
        int index = block[3] & 255;
        if (index >= STEP.length) throw new IOException("Invalid headphone block");
        int out = 0;
        for (int i = 0; i < 480; i++) {
            int next = sample;
            if (i < 479) {
                int code = (block[5 + i / 2] >> ((i & 1) == 0 ? 4 : 0)) & 15;
                next = advance(sample, index, code);
                index = Math.max(0, Math.min(88, index + INDEX_CHANGE[code & 7]));
            }
            pcm[out++] = (short)sample;
            pcm[out++] = (short)sample;
            short middle = (short)((sample + next) / 2);
            pcm[out++] = middle;
            pcm[out++] = middle;
            sample = next;
        }
    }

    private LiveAudio() {}
}
