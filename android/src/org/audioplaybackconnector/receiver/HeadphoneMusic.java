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
    final boolean opus;
    private final short[] chunk;
    private int filled;
    private volatile boolean closed;
    volatile boolean ready, failed;
    private long queuedFrames, lastOutput;
    private final MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();

    HeadphoneMusic(LiveBuffer output, boolean opus) {
        super("APC music decoder");
        this.output = output;
        this.opus = opus;
        chunk = new short[opus ? LiveBuffer.SAMPLES : 2 * LiveAudio.FRAMES];
    }

    static int packetLength(int kind) {
        switch (kind) {
        case 0xfb: return 203;
        case 0xfc: case 0xfd: return 243;
        case 0xfe: return 291;
        default: return LiveAudio.BLOCK_BYTES;
        }
    }

    private MediaFormat format() {
        MediaFormat f = MediaFormat.createAudioFormat(opus ? "audio/opus" : "audio/mpeg",
                opus ? LiveBuffer.RATE : LiveAudio.RATE, 2);
        if (opus) {
            // Raw RFCOMM packets have no container headers or seek position.
            byte[] head = {'O','p','u','s','H','e','a','d',1,2,0,0,(byte)0x80,(byte)0xbb,0,0,0,0,0};
            f.setByteBuffer("csd-0", ByteBuffer.wrap(head));
            f.setByteBuffer("csd-1", ByteBuffer.wrap(new byte[8]));
            ByteBuffer preroll = ByteBuffer.allocate(8).order(ByteOrder.nativeOrder());
            preroll.putLong(0, 80000000L);
            f.setByteBuffer("csd-2", preroll);
        }
        return f;
    }

    boolean offer(byte[] packet, int length) {
        return ready && !failed && !closed && packets.offer(Arrays.copyOf(packet, length));
    }

    synchronized void shutdown() { closed = true; interrupt(); }

    private synchronized void publish(ByteBuffer bytes) {
        if (closed) return;
        while (bytes.remaining() >= 2) {
            chunk[filled++] = bytes.getShort();
            if (filled == chunk.length) { output.offer(chunk, 0, opus); filled = 0; }
        }
    }

    private void drain(MediaCodec codec) {
        for (;;) {
            int index = codec.dequeueOutputBuffer(info, 0);
            if (index == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                MediaFormat f = codec.getOutputFormat();
                if (f.getInteger(MediaFormat.KEY_SAMPLE_RATE) != (opus ? LiveBuffer.RATE : LiveAudio.RATE) ||
                    f.getInteger(MediaFormat.KEY_CHANNEL_COUNT) != 2 ||
                    (f.containsKey(MediaFormat.KEY_PCM_ENCODING) &&
                     f.getInteger(MediaFormat.KEY_PCM_ENCODING) != AudioFormat.ENCODING_PCM_16BIT))
                    throw new IllegalStateException("Unexpected music output format");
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
            MediaFormat f = format();
            codec = MediaCodec.createDecoderByType(f.getString(MediaFormat.KEY_MIME));
            codec.configure(f, null, null, 0);
            codec.start();
            ready = true;
            long lastPacket = 0;
            while (!closed) {
                byte[] packet = packets.poll(10, TimeUnit.MILLISECONDS);
                if (packet != null) {
                    long arrived = SystemClock.elapsedRealtime();
                    if (arrived - lastPacket > 250) lastOutput = arrived;
                    lastPacket = arrived;
                    int frames = opus ? 1 : 2;
                    for (int frame = 0; frame < frames && !closed; frame++) {
                        long deadline = SystemClock.elapsedRealtime() + 100;
                        int index;
                        while ((index = codec.dequeueInputBuffer(2000)) < 0) {
                            drain(codec);
                            if (closed) return;
                            if (SystemClock.elapsedRealtime() >= deadline)
                                throw new IllegalStateException("Music decoder input stalled");
                        }
                        ByteBuffer input = codec.getInputBuffer(index);
                        input.clear();
                        int frameBytes = (packet.length - 3) / frames;
                        input.put(packet, 3 + frameBytes * frame, frameBytes);
                        codec.queueInputBuffer(index, 0, frameBytes, queuedFrames++ * (opus ? 40000L : 24000L), 0);
                        drain(codec);
                    }
                    long now = SystemClock.elapsedRealtime();
                    if (lastOutput == 0) lastOutput = now;
                    if (now - lastOutput > 350 && queuedFrames >= 12)
                        throw new IllegalStateException("Music decoder output stalled");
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
