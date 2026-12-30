package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.os.SystemClock;
import android.util.Log;
import android.view.KeyEvent;
import android.widget.Button;
import java.util.Arrays;
import java.util.List;

/**
 * Who made this, for a player who got the app through another app (a catalogue or a store) and so may never have seen its GitHub
 * page. Android names the app that installed this one. Nothing shows for an APK opened from a browser or a file manager, one
 * put in over adb, or this app's own update. Shown before anything else, once for each version that came that way. Nothing is
 * sent anywhere, and nothing in the game is held back.
 */
final class ChronicleTwoOrigin {
    private static final String TAG = "ChronicleTwo";
    /** Android's own hand in an install: it says nothing about where the APK came from. */
    private static final List<String> PLAIN = Arrays.asList("com.android.packageinstaller", "com.google.android.packageinstaller",
            "com.android.shell", "com.android.documentsui", "com.google.android.documentsui");

    private static final int READ_SECONDS = 30; // before Play can be pressed

    private ChronicleTwoOrigin() {}

    /** Shows the notice if it is due, then goes on with next. */
    static void show(Activity activity, Runnable next) {
        PackageManager packages = activity.getPackageManager();
        String from = null;
        long version = 0;
        try {
            from = packages.getInstallSourceInfo(activity.getPackageName()).getInstallingPackageName();
            PackageInfo own = packages.getPackageInfo(activity.getPackageName(), 0);
            version = own.getLongVersionCode();
        } catch (PackageManager.NameNotFoundException e) {
            Log.w(TAG, "origin: " + e);
        }
        Log.i(TAG, "origin: installed by " + from);
        SharedPreferences prefs = activity.getSharedPreferences("origin", Activity.MODE_PRIVATE);
        if (from == null || from.equals(activity.getPackageName()) || PLAIN.contains(from) || prefs.getLong("told", -1) == version) {
            next.run();
            return;
        }
        long told = version;
        AlertDialog dialog = new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("Made by SirTobyGirl")
                .setMessage("You installed this through " + name(packages, from) + ". This dual-screen version was made by SirTobyGirl, for the AYN Thor. "
                        + "It is built on ChronicleTwo by TheMoonPeople.\n\n"
                        + "Help, news and every version are on GitHub: github.com/SirTobyGirl/Chronicle2-Dual-Screen\n\n"
                        + "It is a free fan project, not connected with Sony or Level-5. No game files are inside: "
                        + "you need your own disc. If you paid for this app, you paid somebody who did not make it.")
                .setPositiveButton("Play", (d, w) -> {
                    prefs.edit().putLong("told", told).commit(); // at once: it is not asked again if the game then fails to start
                    next.run();
                })
                .setNegativeButton("GitHub", null)
                .setNeutralButton("Support on Ko-fi", null)
                .setCancelable(false)
                .create();
        ChronicleTwoPrompts.show(activity, dialog);
        // Set here so that a look at either page does not close the notice.
        dialog.getButton(AlertDialog.BUTTON_NEGATIVE).setOnClickListener(v -> ChronicleTwoPrompts.open(activity, ChronicleTwoPrompts.GITHUB));
        dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(v -> ChronicleTwoPrompts.open(activity, ChronicleTwoPrompts.KOFI));
        Button play = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
        play.setEnabled(false);
        long ready = SystemClock.elapsedRealtime() + READ_SECONDS * 1000L;
        play.post(new Runnable() {
            @Override
            public void run() {
                if (!dialog.isShowing() || activity.isDestroyed()) return;
                long left = ready - SystemClock.elapsedRealtime();
                play.setEnabled(left <= 0);
                play.setText(left > 0 ? "Play in " + (left + 999) / 1000 : "Play");
                if (left > 0) play.postDelayed(this, (left - 1) % 1000 + 1);
            }
        });
        // A controller's A is Play until the d-pad has picked a button: on a touch screen none is picked at first.
        dialog.setOnKeyListener((d, key, event) -> {
            if (key != KeyEvent.KEYCODE_BUTTON_A || dialog.getWindow().getDecorView().findFocus() instanceof Button) return false;
            if (event.getAction() == KeyEvent.ACTION_UP && play.isEnabled()) play.performClick();
            return true;
        });
    }

    private static String name(PackageManager packages, String from) {
        try {
            return packages.getApplicationLabel(packages.getApplicationInfo(from, 0)).toString();
        } catch (PackageManager.NameNotFoundException e) {
            return "another app";
        }
    }
}
