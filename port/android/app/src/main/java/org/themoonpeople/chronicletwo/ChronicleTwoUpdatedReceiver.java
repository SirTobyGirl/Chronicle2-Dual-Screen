package org.themoonpeople.chronicletwo;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** Reopens the game after the APK updater replaced it (ChronicleTwoUpdater.java), so the player is not left at home. */
public final class ChronicleTwoUpdatedReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context context, Intent intent) {
        if (!Intent.ACTION_MY_PACKAGE_REPLACED.equals(intent.getAction())) return;
        // Only after the app updated itself: a marker the updater leaves just before it commits the install.
        java.io.File root = context.getExternalFilesDir(null);
        java.io.File marker = new java.io.File(root != null ? root : context.getFilesDir(), "updates/.relaunch");
        if (!marker.delete()) return;
        Intent launch = new Intent(context, ChronicleTwoActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        try {
            context.startActivity(launch);
        } catch (RuntimeException e) {
            android.util.Log.w("ChronicleTwo", "updater: could not reopen the game: " + e);
        }
    }
}
