package org.audioplaybackconnector.receiver;

import java.util.concurrent.TimeUnit;

/** A bounded queue of decoded 10 ms stereo blocks, with one reader and one player. */
final class LiveBuffer {
    static final int RATE = 48000;
    static final int SAMPLES = RATE / 100 * 2;
    private final short[][] blocks = new short[40][SAMPLES];
    private short previousLeft, previousRight;
    private int head, count, dropped, arrivals;
    private boolean closed;
    private boolean music;
    private long lastWirePacket, longestWireGap;
    private int wireMillis;

    synchronized void received(int audioMs, boolean isMusic) {
        long now = System.nanoTime();
        if (lastWirePacket != 0) longestWireGap = Math.max(longestWireGap, now - lastWirePacket);
        lastWirePacket = now;
        wireMillis += audioMs;
        music = isMusic;
    }
    private long lastArrival, longestGap;
    private long lastReport = System.nanoTime();

    synchronized void offer(short[] pcm, int offset, boolean fullRate) {
        long now = System.nanoTime();
        if (lastArrival != 0) longestGap = Math.max(longestGap, now - lastArrival);
        lastArrival = now;
        arrivals++;
        while (count >= (music ? blocks.length : 16)) {
            head = (head + 1) % blocks.length;
            count--;
            dropped++;
        }
        short[] dest = blocks[(head + count) % blocks.length];
        if (fullRate) {
            System.arraycopy(pcm, offset, dest, 0, SAMPLES);
        } else {
            for (int i = 0; i < SAMPLES; i += 4) {
                short left = pcm[offset++], right = pcm[offset++];
                dest[i] = (short)((previousLeft + left) / 2);
                dest[i + 1] = (short)((previousRight + right) / 2);
                dest[i + 2] = previousLeft = left;
                dest[i + 3] = previousRight = right;
            }
        }
        count++;
        notifyAll();
    }

    synchronized boolean take(short[] block, int minimum) throws InterruptedException {
        while (!closed && count == 0) wait();
        // A short notification can be followed by an idle Windows capture endpoint.
        // Start its tail even if no more packets arrive to complete the prefill.
        long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(minimum * (music ? 16L : 10L));
        while (!closed && count < minimum) {
            long remaining = deadline - System.nanoTime();
            if (remaining <= 0) break;
            TimeUnit.NANOSECONDS.timedWait(this, remaining);
        }
        if (closed) return false;
        System.arraycopy(blocks[head], 0, block, 0, block.length);
        head = (head + 1) % blocks.length;
        count--;
        return true;
    }

    static final class Stats {
        final long wire, audio, gap, decodeGap;
        final int dropped;
        Stats(long wire, long audio, long gap, long decodeGap, int dropped) {
            this.wire = wire; this.audio = audio; this.gap = gap;
            this.decodeGap = decodeGap; this.dropped = dropped;
        }
    }

    synchronized Stats report() {
        long now = System.nanoTime();
        long elapsed = Math.max(1L, now - lastReport);
        Stats value = new Stats(Math.round(wireMillis * 1e8 / elapsed), Math.round(arrivals * 1e9 / elapsed),
                TimeUnit.NANOSECONDS.toMillis(longestWireGap), TimeUnit.NANOSECONDS.toMillis(longestGap), dropped);
        longestGap = 0;
        longestWireGap = 0;
        wireMillis = 0;
        arrivals = 0;
        lastReport = now;
        return value;
    }

    synchronized void close() {
        closed = true;
        notifyAll();
    }
}
