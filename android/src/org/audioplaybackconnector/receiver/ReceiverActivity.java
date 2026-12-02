package org.audioplaybackconnector.receiver;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.bluetooth.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.os.*;
import android.net.Uri;
import android.provider.Settings;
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
        Button background = new Button(this);
        background.setText(label("后台运行设置", "Background settings"));
        background.setOnClickListener(v -> showBackgroundSettings(false));
        layout.addView(background);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(layout);
        setContentView(scroll);
        listen.setOnClickListener(v -> {
            if (PlaybackService.active) { stopService(new Intent(this, PlaybackService.class)); return; }
            if (!allowed()) {
                requestPermissions(new String[]{Manifest.permission.BLUETOOTH_CONNECT}, 1);
                return;
            }
            int index = devices.getSelectedItemPosition();
            if (index >= 0 && index < paired.size()) {
                String address = paired.get(index).getAddress();
                startForegroundService(new Intent(this, PlaybackService.class).putExtra("computer", address));
                SharedPreferences prefs = getPreferences(MODE_PRIVATE);
                prefs.edit().putString("computer", address).apply();
                if (!prefs.getBoolean("backgroundHintShown", false)) {
                    prefs.edit().putBoolean("backgroundHintShown", true).apply();
                    showBackgroundSettings(true);
                }
            } else { loadDevices(); }
        });
    }

    private String label(String chinese, String english) {
        return "zh".equals(getResources().getConfiguration().getLocales().get(0).getLanguage()) ? chinese : english;
    }

    private boolean batteryExempt() {
        return getSystemService(PowerManager.class).isIgnoringBatteryOptimizations(getPackageName());
    }

    private void showBackgroundSettings(boolean firstListen) {
        boolean exempt = batteryExempt();
        String state = exempt ? label("已允许忽略系统电池优化。", "Battery optimization exemption is enabled.")
            : label("如果锁屏后经常断音，可以申请忽略电池优化。允许后可能增加耗电。",
                    "If audio disconnects with the screen off, you can request a battery optimization exemption. This may use more power.");
        String lock = label("为避免“一键清理”中断接收，可手动锁定任务：\n1. 从屏幕底部上滑并停顿，或按最近任务键。\n2. 长按 APC Receiver 卡片，或点卡片菜单。\n3. 点锁形图标（锁定）。已锁定可跳过。部分手机没有此选项。",
                "To protect playback from Clear all:\n1. Swipe up and hold, or press Recents.\n2. Long-press the APC Receiver card or open its menu.\n3. Tap the padlock (Lock). Skip this if already locked or unavailable.");
        AlertDialog.Builder dialog = new AlertDialog.Builder(this)
            .setTitle(firstListen ? label("锁定最近任务，避免清理中断接收", "Protect playback from Clear all")
                                  : label("后台运行设置", "Background settings"))
            .setMessage(lock + "\n\n" + state)
            .setNegativeButton(label("知道了", "Got it"), null)
            .setNeutralButton(label("应用信息", "App info"), (d, w) -> openAppInfo());
        if (!exempt) dialog.setPositiveButton(label("申请豁免", "Request exemption"), (d, w) -> {
            Uri app = Uri.fromParts("package", getPackageName(), null);
            if (!openSettings(new Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, app))
                    && !openSettings(new Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS))) openAppInfo();
        });
        dialog.show();
    }

    private boolean openSettings(Intent intent) {
        try {
            startActivity(intent);
            return true;
        } catch (ActivityNotFoundException | SecurityException e) {
            return false;
        }
    }

    private void openAppInfo() {
        Uri app = Uri.fromParts("package", getPackageName(), null);
        if (!openSettings(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, app)))
            Toast.makeText(this, label("请从系统设置打开 APC Receiver 的应用信息", "Open APC Receiver in system app settings"),
                    Toast.LENGTH_LONG).show();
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
        String previous = getPreferences(MODE_PRIVATE).getString("computer", "");
        for (int index = 0; index < paired.size(); index++) {
            if (previous.equals(paired.get(index).getAddress())) { devices.setSelection(index); break; }
        }
        refresh();
    }
    private void refresh() {
        devices.setEnabled(!PlaybackService.active);
        listen.setText(PlaybackService.active ? "Stop / 停止" : "Listen / 开始接收");
        status.setText(!allowed() ? "Tap Listen to allow nearby devices / 请授权附近设备" :
            paired.isEmpty() ? "Enable Bluetooth and pair your PC in Settings / 请先开启蓝牙并配对电脑" : PlaybackService.status);
    }
}
