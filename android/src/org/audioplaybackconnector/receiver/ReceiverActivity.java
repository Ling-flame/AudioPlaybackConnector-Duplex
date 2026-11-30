package org.audioplaybackconnector.receiver;

import android.Manifest;
import android.app.Activity;
import android.bluetooth.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.os.*;
import android.view.View;
import android.widget.*;
import java.util.*;

public final class ReceiverActivity extends Activity {
    private final List<BluetoothDevice> paired = new ArrayList<>();
    private Spinner devices;
    private TextView status;
    private Button listen;
    private final BroadcastReceiver changes = new BroadcastReceiver() {
        @Override public void onReceive(Context c, Intent i) { refresh(); }
    };

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int)(20 * getResources().getDisplayMetrics().density);
        layout.setPadding(pad, pad, pad, pad);
        TextView prompt = new TextView(this);
        prompt.setText("Choose your paired computer / 选择已配对的电脑");
        devices = new Spinner(this);
        listen = new Button(this);
        status = new TextView(this);
        layout.addView(prompt); layout.addView(devices); layout.addView(listen); layout.addView(status);
        if (Build.VERSION.SDK_INT >= 35) layout.setOnApplyWindowInsetsListener((v, insets) -> {
            android.graphics.Insets bars = insets.getInsets(android.view.WindowInsets.Type.systemBars());
            v.setPadding(pad + bars.left, pad + bars.top, pad + bars.right, pad + bars.bottom);
            return insets;
        });
        setContentView(layout);
        listen.setOnClickListener(v -> {
            if (PlaybackService.active) { stopService(new Intent(this, PlaybackService.class)); return; }
            if (!allowed()) {
                requestPermissions(new String[]{Manifest.permission.BLUETOOTH_CONNECT}, 1);
                return;
            }
            int index = devices.getSelectedItemPosition();
            if (index >= 0 && index < paired.size()) {
                startForegroundService(new Intent(this, PlaybackService.class)
                    .putExtra("computer", paired.get(index).getAddress()));
            } else { loadDevices(); }
        });
    }

    private boolean allowed() {
        return Build.VERSION.SDK_INT < 31 || checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED;
    }
    @Override protected void onStart() {
        super.onStart();
        IntentFilter filter = new IntentFilter(PlaybackService.UPDATE);
        if (Build.VERSION.SDK_INT >= 33) registerReceiver(changes, filter, Context.RECEIVER_NOT_EXPORTED);
        else registerReceiver(changes, filter);
        loadDevices();
    }
    @Override protected void onStop() { unregisterReceiver(changes); super.onStop(); }
    @Override public void onRequestPermissionsResult(int request, String[] perms, int[] results) {
        super.onRequestPermissionsResult(request, perms, results);
        loadDevices();
    }
    private void loadDevices() {
        paired.clear();
        List<String> labels = new ArrayList<>();
        BluetoothAdapter adapter = getSystemService(BluetoothManager.class).getAdapter();
        if (allowed() && adapter != null && adapter.isEnabled()) {
            paired.addAll(adapter.getBondedDevices());
            for (BluetoothDevice d : paired) labels.add(d.getName() + "  " + d.getAddress());
        }
        devices.setAdapter(new ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, labels));
        refresh();
    }
    private void refresh() {
        devices.setEnabled(!PlaybackService.active);
        listen.setText(PlaybackService.active ? "Stop / 停止" : "Listen / 开始接收");
        status.setText(!allowed() ? "Tap Listen to allow nearby devices / 请授权附近设备" :
            paired.isEmpty() ? "Enable Bluetooth and pair your PC in Settings / 请先开启蓝牙并配对电脑" : PlaybackService.status);
    }
}
