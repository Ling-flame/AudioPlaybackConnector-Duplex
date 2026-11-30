package org.audioplaybackconnector.receiver;

import android.app.*;
import android.bluetooth.*;
import android.content.*;
import android.media.*;
import android.os.*;
import java.io.*;
import java.util.UUID;

public final class PlaybackService extends Service {
    static final String UPDATE = "org.audioplaybackconnector.receiver.UPDATE";
    static volatile boolean active;
    static volatile String status = "";
    private static final UUID SERVICE_ID = UUID.fromString("f02058d3-c548-47d4-8bff-c66935eaa723");
    private static final String CHANNEL = "playback";
    private final Handler main = new Handler(Looper.getMainLooper());
    private BluetoothServerSocket listener;
    private BluetoothSocket peer;
    private volatile boolean stopped;
    private void notifyUi() { sendBroadcast(new Intent(UPDATE).setPackage(getPackageName())); }

    @Override public IBinder onBind(Intent i) { return null; }
    @Override public int onStartCommand(Intent i, int flags, int startId) {
        if (active) return START_NOT_STICKY;
        String address = i == null ? null : i.getStringExtra("computer");
        if (!BluetoothAdapter.checkBluetoothAddress(address)) { stopSelf(); return START_NOT_STICKY; }
        NotificationManager notifications = getSystemService(NotificationManager.class);
        notifications.createNotificationChannel(new NotificationChannel(CHANNEL, "PC audio", NotificationManager.IMPORTANCE_LOW));
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, ReceiverActivity.class),
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        startForeground(1, new Notification.Builder(this, CHANNEL).setSmallIcon(android.R.drawable.ic_media_play)
            .setContentTitle("APC Receiver").setContentText("Bluetooth audio from the selected PC").setContentIntent(open).build());
        active = true;
        status = "Waiting for PC / 等待电脑连接";
        notifyUi();
        new Thread(() -> receive(address), "RFCOMM audio").start();
        return START_NOT_STICKY;
    }
    private void update(String value) {
        main.post(() -> { if (!stopped) { status = value; notifyUi(); } });
    }
    private void receive(String address) {
        String error = "";
        try (BluetoothServerSocket server = getSystemService(BluetoothManager.class).getAdapter()
                 .listenUsingRfcommWithServiceRecord("APC Receiver", SERVICE_ID)) {
            synchronized (this) { if (stopped) return; listener = server; }
            while (!stopped) {
                try (BluetoothSocket socket = server.accept()) {
                    if (!address.equalsIgnoreCase(socket.getRemoteDevice().getAddress())) continue;
                    synchronized (this) { if (stopped) return; peer = socket; }
                    try { play(socket.getInputStream()); }
                    catch (IOException e) { if (!stopped) update("Disconnected. Waiting for PC / 已断开，等待电脑"); }
                    finally { synchronized (this) { peer = null; } }
                }
            }
        } catch (Exception e) { error = e.toString(); }
        finally {
            final String cause = error;
            main.post(() -> { if (!stopped) { status = cause; stopSelf(); } });
        }
    }
    private void play(InputStream stream) throws IOException {
        DataInputStream input = new DataInputStream(stream);
        if (input.readInt() != 0x41504331) throw new IOException("Unsupported stream");
        int min = AudioTrack.getMinBufferSize(32000, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT);
        if (min <= 0) throw new IllegalStateException("32 kHz stereo playback unavailable");
        AudioTrack track = new AudioTrack.Builder()
            .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
            .setAudioFormat(new AudioFormat.Builder().setSampleRate(32000)
                .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).setEncoding(AudioFormat.ENCODING_PCM_16BIT).build())
            .setBufferSizeInBytes(Math.max(min, 5120)).setTransferMode(AudioTrack.MODE_STREAM).build();
        try {
            track.play();
            update("Receiving PC audio / 正在接收电脑音频");
            byte[] encoded = new byte[640];
            short[] pcm = new short[encoded.length];
            while (!stopped) {
                input.readFully(encoded);
                for (int n = 0; n < pcm.length; n++) {
                    int bits = ~encoded[n] & 255;
                    int magnitude = (((bits & 15) * 8 + 132) << ((bits >> 4) & 7)) - 132;
                    pcm[n] = (short)((bits & 128) == 0 ? magnitude : -magnitude);
                }
                for (int offset = 0; offset < pcm.length && !stopped;) {
                    int written = track.write(pcm, offset, pcm.length - offset, AudioTrack.WRITE_BLOCKING);
                    if (written <= 0) throw new IOException("AudioTrack write failed: " + written);
                    offset += written;
                }
            }
        } finally { track.release(); }
    }
    @Override public synchronized void onDestroy() {
        stopped = true;
        try { if (listener != null) listener.close(); } catch (IOException ignored) {}
        try { if (peer != null) peer.close(); } catch (IOException ignored) {}
        active = false;
        if (status.startsWith("Waiting") || status.startsWith("Receiving") || status.startsWith("Disconnected")) status = "";
        notifyUi();
        super.onDestroy();
    }
}
