package org.audioplaybackconnector.receiver;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Intent;
import android.graphics.Bitmap;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;

/** Exercise the release dashboard with a deterministic service report on an emulator. */
public final class DashboardCheck extends Instrumentation {
    @Override public void onCreate(Bundle args) { super.onCreate(args); start(); }

    private static boolean contains(View view, String expected) {
        if (view instanceof TextView && expected.contentEquals(((TextView)view).getText())) return true;
        if (view instanceof ViewGroup) {
            ViewGroup group = (ViewGroup)view;
            for (int i=0; i<group.getChildCount(); i++)
                if (contains(group.getChildAt(i), expected)) return true;
        }
        return false;
    }

    @Override public void onStart() {
        Bundle result = new Bundle();
        try {
            String format = "Opus · 48 kHz · 48 kb/s · 2 ch";
            PlaybackService.active = true;
            PlaybackService.sourceName = "Studio PC";
            PlaybackService.audio = new PlaybackService.AudioState("APC3", format,
                    SystemClock.elapsedRealtime()-12000, 30, 200, 2, new LiveBuffer.Stats(100,99,45,48,3), "");
            Activity activity = startActivitySync(new Intent(getTargetContext(), ReceiverActivity.class)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
            waitForIdleSync();
            runOnMainSync(()->{
                View root = activity.getWindow().getDecorView();
                if (!contains(root, format) || !contains(root, "99 /s") || !contains(root, "2 / 3"))
                    throw new AssertionError("Dashboard did not render negotiated format and counters");
            });
            Bitmap image = getUiAutomation().takeScreenshot();
            try (FileOutputStream out = new FileOutputStream(new File(getTargetContext().getExternalFilesDir(null), "dashboard.png"))) {
                if (!image.compress(Bitmap.CompressFormat.PNG,100,out)) throw new AssertionError("Screenshot failed");
            }
            result.putString("dashboard", "passed");
            finish(Activity.RESULT_OK, result);
        } catch (Throwable error) {
            result.putString("error", android.util.Log.getStackTraceString(error));
            finish(Activity.RESULT_CANCELED, result);
        }
    }
}
