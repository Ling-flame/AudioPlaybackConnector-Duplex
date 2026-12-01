package org.audioplaybackconnector.receiver;

import java.util.concurrent.TimeUnit;

/** A bounded queue of independently decodable 10 ms blocks, with one reader and one player. */
final class LiveBuffer {
    private final byte[][] blocks = new byte[16][LiveAudio.BLOCK_BYTES];
    private int head, count, dropped, arrivals;
    private boolean closed;
    private long lastArrival, longestGap;
    private long lastReport = System.nanoTime();

    synchronized void offer(byte[] block) {
        long now = System.nanoTime();
        if (lastArrival != 0) longestGap = Math.max(longestGap, now - lastArrival);
        lastArrival = now;
        arrivals++;
        if (count == blocks.length) {
            head = (head + 1) % blocks.length;
            count--;
            dropped++;
        }
        System.arraycopy(block, 0, blocks[(head + count) % blocks.length], 0, block.length);
        count++;
        notifyAll();
    }

    synchronized boolean take(byte[] block, int minimum) throws InterruptedException {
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
        String value = "input " + blocksPerSecond + "/s · max gap " + TimeUnit.NANOSECONDS.toMillis(longestGap) +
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
