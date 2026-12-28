package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.app.AlertDialog;
import android.util.Log;
import java.io.File;

/**
 * Asked before anything else, the ten minutes of converting a disc included: can this device's graphics run the game at all? Without
 * this the game closed at its start with a crash report that helps nobody. A Snapdragon whose own driver is too old is offered the
 * Turnip driver the app carries (ChronicleTwoDriver), which knows Vulkan 1.3 on the Adreno 6xx as well; it is untested there and the
 * message says so. Every other device gets a plain no.
 */
final class ChronicleTwoGraphics {
    private static final String TAG = "ChronicleTwo";

    private ChronicleTwoGraphics() {}

    /** Empty when the device's own driver can run the game, else its name and what it lacks, on two lines (android_gpu_check.cpp). */
    private static native String nativeRefused();

    /** Runs {@code next} when the game can start, with the device's driver or the one the player chose. */
    static void check(Activity activity, File runDir, Runnable next) {
        // With another driver chosen the device's own does not matter; ChronicleTwoDriver counts the starts that fail.
        if (ChronicleTwoDriver.chosen(runDir)) {
            next.run();
            return;
        }
        String refused = refused(activity);
        if (refused.isEmpty()) {
            next.run();
            return;
        }
        explain(activity, runDir, refused, false, next);
    }

    /** After the other driver failed too: back to the device's own if that one can run the game, else the plain truth. */
    static void afterFailure(Activity activity, File runDir, Runnable usable, Runnable next) {
        String refused = refused(activity);
        if (refused.isEmpty()) {
            usable.run();
        } else {
            explain(activity, runDir, refused, true, next);
        }
    }

    private static String refused(Activity activity) {
        // Test aid: --es chronicle.graphics "Adreno (TM) 650|Vulkan 1.3 (it has 1.1)" acts as if this were the device's driver.
        String aid = activity.getIntent().getStringExtra("chronicle.graphics");
        return aid != null ? aid.replace('|', '\n') : nativeRefused();
    }

    private static void explain(Activity activity, File runDir, String refused, boolean failed, Runnable next) {
        int split = refused.indexOf('\n');
        String name = split > 0 ? refused.substring(0, split) : "this device's graphics";
        String lacks = refused.substring(split + 1);
        Log.w(TAG, "graphics: " + name + " lacks " + lacks + (failed ? ", and the other driver did not start the game" : ""));
        AlertDialog.Builder dialog = new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setCancelable(false);
        String details = "\n\nDetails: " + name + " lacks " + lacks + ".";
        if (name.matches("Adreno \\(TM\\) [67]\\d\\d.*") && ChronicleTwoDriver.carried(activity, runDir)) {
            dialog.setTitle(failed ? "The other graphics driver did not work" : "This device needs another graphics driver")
                    .setMessage((failed
                            ? "The game closed soon after starting twice with it, and this device's own driver is too old for the "
                                    + "game. So it may not run here. You can try once more."
                            : "Its own is too old for the game. This app carries a newer one, Turnip: free, open source, and only used by "
                                    + "this game.\n\nIt has not been tested on this device, so the game may still not start, or may "
                                    + "show errors.") + details)
                    .setPositiveButton(failed ? "Try again" : "Try it", (d, w) -> {
                        ChronicleTwoDriver.choose(runDir);
                        next.run();
                    });
        } else {
            dialog.setTitle("The game cannot run on this device")
                    .setMessage("Its graphics chip or driver lacks something the game cannot do without. There is nothing wrong with your "
                            + "disc image or the installation, and installing again will not help." + details);
        }
        dialog.setNegativeButton("Close", (d, w) -> activity.finishAndRemoveTask());
        ChronicleTwoPrompts.show(activity, dialog.create());
    }
}
