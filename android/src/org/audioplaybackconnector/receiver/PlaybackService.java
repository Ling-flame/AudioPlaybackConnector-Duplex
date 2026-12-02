package org.audioplaybackconnector.receiver;

import android.app.*;
import android.bluetooth.*;
import android.content.*;
import android.media.*;
import android.os.*;
import java.io.*;
import java.util.UUID;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

public final class PlaybackService extends Service {
    static final String UPDATE = "org.audioplaybackconnector.receiver.UPDATE";
    static volatile boolean active;
    static volatile String status = "";
    static volatile AudioState audio;
    static volatile String sourceName="";
    static volatile int peak;
    static volatile long levelTime;
    static final class AudioState {
        final String protocol, format, reason;
        final int buffer, prefill, underruns;
        final LiveBuffer.Stats stats;
        final long since;
        AudioState(String protocol, String format, long since, int buffer, int prefill, int underruns, LiveBuffer.Stats stats, String reason) {
            this.protocol = protocol; this.format = format; this.since = since; this.buffer = buffer;
            this.prefill = prefill; this.underruns = underruns; this.stats = stats; this.reason = reason;
        }
    }
    private static final UUID SERVICE_ID = UUID.fromString("f02058d3-c548-47d4-8bff-c66935eaa723");
    private static final String CHANNEL = "playback";
    private final Handler main = new Handler(Looper.getMainLooper());
    private BluetoothServerSocket listener;
    private BluetoothSocket peer;
    private volatile boolean stopped;
    private void notifyUi() { sendBroadcast(new Intent(UPDATE).setPackage(getPackageName())); }

    @Override public IBinder onBind(Intent i) { return null; }
    @Override public int onStartCommand(Intent i, int flags, int startId) {
        if (active) return START_REDELIVER_INTENT;
        String address = i == null ? null : i.getStringExtra("computer");
        if (address == null || !BluetoothAdapter.checkBluetoothAddress(address) ||
            (Build.VERSION.SDK_INT >= 31 && checkSelfPermission(android.Manifest.permission.BLUETOOTH_CONNECT)
                != android.content.pm.PackageManager.PERMISSION_GRANTED)) { stopSelf(); return START_NOT_STICKY; }
        NotificationManager notifications = getSystemService(NotificationManager.class);
        notifications.createNotificationChannel(new NotificationChannel(CHANNEL, "PC audio", NotificationManager.IMPORTANCE_LOW));
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, ReceiverActivity.class),
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        startForeground(1, new Notification.Builder(this, CHANNEL).setSmallIcon(getResources().getIdentifier("bridge_mono","drawable",getPackageName()))
            .setOngoing(true).setContentTitle("BlueDuplex").setContentText("Bluetooth audio from the selected PC").setContentIntent(open).build());
        active = true;
        status = "Waiting for PC / 等待电脑连接";
        notifyUi();
        new Thread(() -> receive(address), "RFCOMM audio").start();
        // On system restart Android supplies the same user-selected peer.
        return START_REDELIVER_INTENT;
    }
    private void update(String value, AudioState snapshot) {
        main.post(() -> { if (!stopped) { audio = snapshot; status = value; notifyUi(); } });
    }
    private void receive(String address) {
        String error = "";
        try (BluetoothServerSocket server = getSystemService(BluetoothManager.class).getAdapter()
                 .listenUsingRfcommWithServiceRecord("BlueDuplex", SERVICE_ID)) {
            synchronized (this) { if (stopped) return; listener = server; }
            while (!stopped) {
                try (BluetoothSocket socket = server.accept()) {
                    if (!address.equalsIgnoreCase(socket.getRemoteDevice().getAddress())) continue;
                    synchronized (this) { if (stopped) return; peer = socket; }
                    String name=null;
                    try { name=socket.getRemoteDevice().getName(); } catch(SecurityException ignored) {}
                    sourceName=name==null || name.isEmpty() ? address : name;
                    try { play(socket); }
                    catch (IOException ignored) { /* Socket closed. The listener accepts the next session. */ }
                    finally { synchronized (this) { peer = null; }
                        if (!stopped) update("Disconnected. Waiting for PC / 已断开，等待电脑", null);
                    }
                }
            }
        } catch (Exception e) { error = e.toString(); }
        finally {
            final String cause = error;
            main.post(() -> { if (!stopped) { status = cause; stopSelf(); } });
        }
    }
    private void play(BluetoothSocket socket) throws IOException {
        android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_AUDIO);
        DataInputStream input = new DataInputStream(socket.getInputStream());
        OutputStream feedback = socket.getOutputStream();
        feedback.write(new byte[]{65, 80, 67, 51});
        feedback.flush();
        int header = input.readInt();
        boolean autoRoute = header == 0x41504333;
        boolean live = autoRoute || header == 0x41504332;
        if (!live && header != 0x41504331) throw new IOException("Unsupported stream");
        int rate = live ? LiveBuffer.RATE : 32000;
        int min = AudioTrack.getMinBufferSize(rate, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT);
        if (min <= 0) throw new IllegalStateException("Stereo playback unavailable");
        AudioTrack track = new AudioTrack.Builder()
            .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
            .setAudioFormat(new AudioFormat.Builder().setSampleRate(rate)
                .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).setEncoding(AudioFormat.ENCODING_PCM_16BIT).build())
            .setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY)
            .setBufferSizeInBytes(Math.max(min, live ? LiveBuffer.SAMPLES * 2 * 6 : 5120)).setTransferMode(AudioTrack.MODE_STREAM).build();
        try {
            if (live) {
                track.setBufferSizeInFrames(3 * LiveBuffer.RATE / 100);
                playLive(socket, input, feedback, track, autoRoute);
            } else {
                track.play();
                update("", new AudioState("APC1", "G.711 μ-law · 32 kHz · 512 kb/s", SystemClock.elapsedRealtime(),
                        track.getBufferSizeInFrames() * 1000 / rate, 0, 0, null, ""));
                byte[] encoded = new byte[640];
                short[] pcm = new short[encoded.length];
                while (!stopped) {
                    input.readFully(encoded);
                    for (int n = 0; n < pcm.length; n++) {
                        int bits = ~encoded[n] & 255;
                        int magnitude = (((bits & 15) * 8 + 132) << ((bits >> 4) & 7)) - 132;
                        pcm[n] = (short)((bits & 128) == 0 ? magnitude : -magnitude);
                    }
                    writeAudio(track, pcm);
                }
            }
        } finally { track.release(); }
    }

    private void writeAudio(AudioTrack track, short[] pcm) throws IOException {
        int maximum = 0;
        for (int i = 0; i < pcm.length; i += 7) maximum = Math.max(maximum, Math.abs((int)pcm[i]));
        peak = maximum;
        levelTime = SystemClock.elapsedRealtime();
        for (int offset = 0; offset < pcm.length && !stopped;) {
            int written = track.write(pcm, offset, pcm.length - offset, AudioTrack.WRITE_BLOCKING);
            if (written <= 0) throw new IOException("AudioTrack write failed: " + written);
            offset += written;
        }
    }

    private static void readRoute(AudioTrack track, AtomicBoolean headphones) {
        AudioDeviceInfo device = track.getRoutedDevice();
        if (device == null) return;
        switch (device.getType()) {
        case AudioDeviceInfo.TYPE_BLUETOOTH_A2DP:
        case AudioDeviceInfo.TYPE_BLUETOOTH_SCO:
        case AudioDeviceInfo.TYPE_HEARING_AID:
        case AudioDeviceInfo.TYPE_BLE_HEADSET:
        case AudioDeviceInfo.TYPE_BLE_SPEAKER:
        case AudioDeviceInfo.TYPE_BLE_BROADCAST:
            headphones.set(true);
            break;
        default:
            headphones.set(false);
        }
    }

    private void playLive(BluetoothSocket socket, DataInputStream input, OutputStream feedback,
                          AudioTrack track, boolean autoRoute) throws IOException {
        AtomicBoolean headphoneRoute = new AtomicBoolean();
        AtomicBoolean compactStream = new AtomicBoolean();
        AtomicBoolean opusStream = new AtomicBoolean();
        AtomicBoolean musicStream = new AtomicBoolean();
        AtomicBoolean preferStable = new AtomicBoolean();
        AtomicBoolean adaptive = new AtomicBoolean();
        AtomicBoolean preferLowerStereo = new AtomicBoolean();
        AtomicInteger musicRate = new AtomicInteger();
        AtomicReference<String> reason = new AtomicReference<>("");
        AudioRouting.OnRoutingChangedListener routes = routing -> readRoute(track, headphoneRoute);
        if (autoRoute) track.addOnRoutingChangedListener(routes, main);
        LiveBuffer buffer = new LiveBuffer();
        Thread reader = new Thread(() -> {
            byte[] block = new byte[291];
            short[] decoded = new short[8 * LiveAudio.FRAMES];
            int requested = 0x80, credit = 0, expectedSequence = -1;
            boolean advertised = false, supportsOpus = false;
            HeadphoneMusic decoder = null;
            try {
                while (!stopped) {
                    input.readFully(block, 0, 3);
                    int kind = block[2] & 255;
                    boolean opus = autoRoute && (kind == 0xfb || kind == 0xfc);
                    boolean music = opus || (autoRoute && (kind == 0xfe || kind == 0xfd));
                    boolean mono = autoRoute && kind == 0xff;
                    int length = music ? HeadphoneMusic.packetLength(kind) : LiveAudio.BLOCK_BYTES;
                    input.readFully(block, 3, length - 3);
                    buffer.received(opus || mono ? 40 : (music ? 48 : 10), music);
                    if (!music && musicStream.get() && decoder != null) {
                        decoder.shutdown();
                        decoder = null;
                    }
                    if (music) {
                        int sequence = (block[0] & 255) | ((block[1] & 255) << 8);
                        int rate = kind == 0xfd || kind == 0xfb ? 40 : 48;
                        if (musicRate.getAndSet(rate) != rate) {
                            expectedSequence = -1;
                            if (rate == 40 && !preferLowerStereo.get()) reason.set("PC 拥塞或编码回退");
                        }
                        boolean missing = expectedSequence >= 0 && sequence != expectedSequence;
                        if (!preferStable.get() && decoder != null && (missing || !decoder.offer(block, length))) {
                            reason.set(missing ? "音频包不连续" : "解码队列已满");
                            preferStable.set(true);
                        }
                        expectedSequence = (sequence + 1) & 65535;
                    } else {
                        musicRate.set(0);
                        if (mono) {
                            int flags = block[244] & 15;
                            adaptive.set((flags & 1) != 0);
                            supportsOpus = (flags & 8) != 0;
                            if (block[4] == 0 && (flags & 2) != 0) reason.set("PC 发送队列已满");
                            if (block[4] == 0 && (flags & 4) != 0) reason.set("PC 编码器不可用");
                            advertised = block[4] == 1;
                            LiveAudio.decodeHeadphones(block, decoded);
                        } else LiveAudio.decode(block, decoded);
                        for (int i = 0; i < (mono ? 4 : 1); i++)
                            buffer.offer(decoded, i * 2 * LiveAudio.FRAMES, false);
                        expectedSequence = -1;
                    }
                    opusStream.set(opus);
                    musicStream.set(music);
                    compactStream.set(mono || music);
                    boolean wanted = headphoneRoute.get();
                    if (decoder != null && decoder.failed) {
                        reason.set("手机解码器不可用");
                        preferStable.set(true);
                    }
                    boolean eligible = autoRoute && wanted && advertised && !preferStable.get();
                    if (eligible && decoder == null) {
                        decoder = new HeadphoneMusic(buffer, supportsOpus);
                        decoder.start();
                    } else if (!eligible && decoder != null && (!music || preferStable.get())) {
                        decoder.shutdown();
                        decoder = null;
                    }
                    int command = wanted ? 0x81 : 0x80;
                    if (eligible && decoder.ready) {
                        if (decoder.opus) command = preferLowerStereo.get() ? 0x86 : 0x85;
                        else command = !adaptive.get() ? 0x82 : (preferLowerStereo.get() ? 0x84 : 0x83);
                    }
                    if (autoRoute && command != requested) {
                        feedback.write(command);
                        requested = command;
                    }
                    if (++credit >= (mono || music ? 1 : 2)) {
                        feedback.write(credit);
                        feedback.flush();
                        credit = 0;
                    }
                }
            } catch (IOException ignored) {
                // Closing the socket on disconnect or stop also unblocks the player.
            } finally {
                if (decoder != null) decoder.shutdown();
                buffer.close();
            }
        }, "APC Bluetooth input");
        reader.start();
        try {
            short[] pcm = new short[LiveBuffer.SAMPLES];
            int target = 6;
            int minimum = target;
            int previousUnderruns = track.getUnderrunCount();
            int reportBaseline = previousUnderruns;
            long since = SystemClock.elapsedRealtime();
            long nextReport = 0;
            long nextRecovery = 0;
            boolean playing = false;
            int lastRate = 0, musicIntervals = 0, badIntervals = 0;
            while (!stopped && buffer.take(pcm, minimum)) {
                if (!playing) {
                    track.play();
                    playing = true;
                    if (autoRoute) readRoute(track, headphoneRoute);
                }
                writeAudio(track, pcm);
                int underruns = track.getUnderrunCount();
                long now = SystemClock.elapsedRealtime();
                boolean primed = minimum > 1;
                minimum = 1;
                int rate = musicRate.get();
                if (rate != lastRate) {
                    musicIntervals = badIntervals = 0;
                    if (rate != 0 && lastRate == 0) {
                        target = 20;
                        minimum = target;
                        nextRecovery = now + 4000;
                    } else if (rate == 0) target = 6;
                    lastRate = rate;
                } else if (!primed && underruns > previousUnderruns && now >= nextRecovery) {
                    target = Math.min(rate != 0 ? 26 : 12, target + 2);
                    minimum = target;
                    nextRecovery = now + 2000;
                }
                previousUnderruns = underruns;
                if (now >= nextReport) {
                    if (autoRoute) readRoute(track, headphoneRoute);
                    if (musicStream.get()) {
                        if (++musicIntervals > 4 && underruns - reportBaseline >= 2) badIntervals++;
                        else badIntervals = 0;
                        if (badIntervals >= 3) {
                            reason.set("持续播放欠载");
                            if (rate == 48 && adaptive.get()) preferLowerStereo.set(true);
                            else preferStable.set(true);
                            badIntervals = 0;
                        }
                    } else { musicIntervals = 0; badIntervals = 0; }
                    String format = musicStream.get() ? (opusStream.get() ? "Opus · 48 kHz" : "MP3 · 24 kHz") + " · " + rate + " kb/s · 2 ch" :
                            compactStream.get() ? "IMA ADPCM · 12 kHz · 49 kb/s · 1 ch" : "IMA ADPCM · 24 kHz · 196 kb/s · 2 ch";
                    update("", new AudioState(autoRoute ? "APC3" : "APC2", format, since,
                            track.getBufferSizeInFrames() * 1000 / track.getSampleRate(), target * 10, underruns,
                            buffer.report(), compactStream.get() ? reason.get() : ""));
                    reportBaseline = underruns;
                    nextReport = now + 2000;
                }
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            throw new IOException("Playback interrupted", e);
        } finally {
            if (autoRoute) track.removeOnRoutingChangedListener(routes);
            // A decoder or AudioTrack failure must wake a reader blocked in Bluetooth I/O.
            try { socket.close(); } finally {
                try { reader.join(); } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
            }
        }
    }
    @Override public synchronized void onDestroy() {
        stopped = true;
        try { if (listener != null) listener.close(); } catch (IOException ignored) {}
        try { if (peer != null) peer.close(); } catch (IOException ignored) {}
        audio = null;
        active = false;
        if (status.startsWith("Waiting") || status.startsWith("Receiving") || status.startsWith("Disconnected")) status = "";
        notifyUi();
        super.onDestroy();
    }
}
