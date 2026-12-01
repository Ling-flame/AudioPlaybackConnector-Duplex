package org.audioplaybackconnector.receiver;

import android.media.AudioFormat;
import android.media.MediaCodec;
import android.media.MediaFormat;
import android.os.SystemClock;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.TimeUnit;

/** Decode on a separate worker so codec scheduling cannot hold up RFCOMM credits. */
final class HeadphoneMusic extends Thread {
    private final LiveBuffer output;
    private final ArrayBlockingQueue<byte[]> packets = new ArrayBlockingQueue<>(8);
    private final short[] chunk = new short[2 * LiveAudio.FRAMES];
    private int filled;
    private volatile boolean closed;
    volatile boolean ready, failed;
    private long queuedFrames, lastOutput;
    private final MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();

    HeadphoneMusic(LiveBuffer output) { super("APC music decoder"); this.output = output; }

    boolean offer(byte[] packet) {
        return ready && !failed && !closed && packets.offer(Arrays.copyOf(packet, (packet[2] & 255) == 0xfd ? 243 : 291));
    }

    synchronized void shutdown() { closed = true; interrupt(); }

    private synchronized void publish(ByteBuffer bytes) {
        if (closed) return;
        while (bytes.remaining() >= 2) {
            chunk[filled++] = bytes.getShort();
            if (filled == chunk.length) { output.offer(chunk, 0); filled = 0; }
        }
    }

    private void drain(MediaCodec codec) {
        for (;;) {
            int index = codec.dequeueOutputBuffer(info, 0);
            if (index == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                MediaFormat f = codec.getOutputFormat();
                if (f.getInteger(MediaFormat.KEY_SAMPLE_RATE) != 24000 ||
                    f.getInteger(MediaFormat.KEY_CHANNEL_COUNT) != 2 ||
                    (f.containsKey(MediaFormat.KEY_PCM_ENCODING) &&
                     f.getInteger(MediaFormat.KEY_PCM_ENCODING) != AudioFormat.ENCODING_PCM_16BIT))
                    throw new IllegalStateException("Unexpected MP3 output format");
                continue;
            }
            if (index < 0) return;
            try {
                if (info.size > 0) {
                    ByteBuffer b = codec.getOutputBuffer(index).order(ByteOrder.LITTLE_ENDIAN);
                    b.limit(info.offset + info.size).position(info.offset);
                    publish(b);
                    lastOutput = SystemClock.elapsedRealtime();
                }
            } finally { codec.releaseOutputBuffer(index, false); }
        }
    }

    @Override public void run() {
        MediaCodec codec = null;
        try {
            codec = MediaCodec.createDecoderByType("audio/mpeg");
            codec.configure(MediaFormat.createAudioFormat("audio/mpeg", 24000, 2), null, null, 0);
            codec.start();
            ready = true;
            long lastPacket = 0;
            while (!closed) {
                byte[] packet = packets.poll(10, TimeUnit.MILLISECONDS);
                if (packet != null) {
                    long arrived = SystemClock.elapsedRealtime();
                    if (arrived - lastPacket > 250) lastOutput = arrived;
                    lastPacket = arrived;
                    for (int frame = 0; frame < 2 && !closed; frame++) {
                        long deadline = SystemClock.elapsedRealtime() + 100;
                        int index;
                        while ((index = codec.dequeueInputBuffer(2000)) < 0) {
                            drain(codec);
                            if (closed) return;
                            if (SystemClock.elapsedRealtime() >= deadline)
                                throw new IllegalStateException("MP3 decoder input stalled");
                        }
                        ByteBuffer input = codec.getInputBuffer(index);
                        input.clear();
                        int frameBytes = (packet.length - 3) / 2;
                        input.put(packet, 3 + frameBytes * frame, frameBytes);
                        codec.queueInputBuffer(index, 0, frameBytes, queuedFrames++ * 24000L, 0);
                        drain(codec);
                    }
                    long now = SystemClock.elapsedRealtime();
                    if (lastOutput == 0) lastOutput = now;
                    if (now - lastOutput > 350 && queuedFrames >= 12)
                        throw new IllegalStateException("MP3 decoder output stalled");
                }
                drain(codec);
            }
        } catch (Exception e) {
            if (!closed) failed = true;
        } finally {
            ready = false;
            if (codec != null) codec.release();
        }
    }
}
