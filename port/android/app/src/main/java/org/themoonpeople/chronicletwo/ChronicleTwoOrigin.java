package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.pm.PackageManager;
import android.util.Log;
import android.view.KeyEvent;
import android.widget.Button;
import java.util.Arrays;
import java.util.List;

/**
 * This app is given out on its own GitHub page only. Android names the app that installed this one: when that was a catalogue or a
 * store, the game does not start, and a notice says who made it and where to get it. Installing the APK from GitHub over the top puts
 * it right and keeps the saves, which uninstalling would delete, so the notice says that too. An APK opened from a browser or a file
 * manager goes through Android's own installer, and is never held up; nor is one put in over adb, or this app's own update.
 * Nothing is sent anywhere.
 */
final class ChronicleTwoOrigin {
    private static final String TAG = "ChronicleTwo";
    private static final String DOWNLOAD = ChronicleTwoPrompts.GITHUB + "/releases/latest";
    /** Android's own hand in an install, and Obtainium, which takes the APK from the GitHub page the player gave it. */
    private static final List<String> PLAIN = Arrays.asList("com.android.shell", "com.android.documentsui", "com.google.android.documentsui",
            "dev.imranr.obtainium", "dev.imranr.obtainium.fdroid");

    private ChronicleTwoOrigin() {}

    /** Goes on with next, unless another app installed this one. */
    static void check(Activity activity, Runnable next) {
        PackageManager packages = activity.getPackageManager();
        String from = null;
        try {
            from = packages.getInstallSourceInfo(activity.getPackageName()).getInstallingPackageName();
        } catch (PackageManager.NameNotFoundException e) {
            Log.w(TAG, "origin: " + e);
        }
        Log.i(TAG, "origin: installed by " + from);
        // Every maker's own installer has a name of this kind (com.google.android.packageinstaller, com.miui.packageinstaller).
        if (from == null || from.equals(activity.getPackageName()) || from.endsWith(".packageinstaller") || PLAIN.contains(from)) {
            next.run();
            return;
        }
        AlertDialog dialog = new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("Please get this from SirTobyGirl's GitHub")
                .setMessage("You installed this through " + name(packages, from) + ". This dual-screen version was made by SirTobyGirl, for the AYN Thor, "
                        + "and only runs when it comes from its own page. It is free there.\n\n"
                        + "1. Press Get it from GitHub and download the APK in your browser.\n"
                        + "2. Open it and install it over this one.\n\n"
                        + "DO NOT UNINSTALL THIS APP FIRST: that would delete your saves. Installing over it keeps them.\n\n"
                        + "Built on ChronicleTwo by TheMoonPeople. A fan project, not connected with Sony or Level-5. You need your own disc.")
                .setPositiveButton("Get it from GitHub", null)
                .setNegativeButton("Close", (d, w) -> activity.finish())
                .setNeutralButton("Support on Ko-fi", null)
                .setCancelable(false)
                .create();
        ChronicleTwoPrompts.show(activity, dialog);
        // Set here so that a look at either page does not close the notice.
        Button get = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
        get.setOnClickListener(v -> ChronicleTwoPrompts.open(activity, DOWNLOAD));
        dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(v -> ChronicleTwoPrompts.open(activity, ChronicleTwoPrompts.KOFI));
        // A controller's A is the first of them until the d-pad has picked a button: on a touch screen none is picked at first.
        dialog.setOnKeyListener((d, key, event) -> {
            if (key != KeyEvent.KEYCODE_BUTTON_A || dialog.getWindow().getDecorView().findFocus() instanceof Button) return false;
            if (event.getAction() == KeyEvent.ACTION_UP) get.performClick();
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
