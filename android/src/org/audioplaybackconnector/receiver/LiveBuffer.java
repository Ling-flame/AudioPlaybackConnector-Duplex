package org.audioplaybackconnector.receiver;

import java.util.concurrent.TimeUnit;

/** A bounded queue of decoded 10 ms stereo blocks, with one reader and one player. */
final class LiveBuffer {
    private final short[][] blocks = new short[16][LiveAudio.FRAMES * 2];
    private int head, count, dropped, arrivals;
    private boolean closed;
    private long lastArrival, longestGap;
    private long lastReport = System.nanoTime();

    synchronized void offer(short[] pcm, int offset) {
        long now = System.nanoTime();
        if (lastArrival != 0) longestGap = Math.max(longestGap, now - lastArrival);
        lastArrival = now;
        arrivals++;
        if (count == blocks.length) {
            head = (head + 1) % blocks.length;
            count--;
            dropped++;
        }
        System.arraycopy(pcm, offset, blocks[(head + count) % blocks.length], 0, 2 * LiveAudio.FRAMES);
        count++;
        notifyAll();
    }

    synchronized boolean take(short[] block, int minimum) throws InterruptedException {
        while (!closed && count == 0) wait();
        // A short notification can be followed by an idle Windows capture endpoint.
        // Start its tail even if no more packets arrive to complete the prefill.
        long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(minimum * 10L);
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

    synchronized String report() {
        long now = System.nanoTime();
        long blocksPerSecond = Math.round(arrivals * 1e9 / Math.max(1L, now - lastReport));
        String value = "audio " + blocksPerSecond + "/100 · max gap " + TimeUnit.NANOSECONDS.toMillis(longestGap) +
            " ms · dropped " + dropped;
        longestGap = 0;
        arrivals = 0;
        lastReport = now;
        return value;
    }

    synchronized void close() {
        closed = true;
        notifyAll();
    }
}
