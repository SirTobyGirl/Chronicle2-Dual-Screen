package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.app.AlertDialog;
import android.os.Build;
import android.util.Log;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * The graphics driver the app carries: Turnip, from Mesa's own source (port/android/build-turnip.sh), as assets/driver/Turnip.zip. It is
 * put among the drivers the game offers (files/drivers), and one question before the first start offers to use it: the Thor's own
 * driver drops frames that Turnip does not. The choice goes to the game in driver-choice.txt, which it takes into its
 * config.json (thor_settings.cpp), so the options and the lower screen's Settings change it later.
 *
 * A driver that stops the game from starting must not keep it from starting: each start with one is counted in driver-start.txt, which
 * the game removes once it has played for a few seconds. After two that did not get there the device's own is back.
 */
final class ChronicleTwoDriver {
    private static final String TAG = "ChronicleTwo";
    private static final String ASSET = "driver/Turnip.zip";
    private static final String NAME = "Turnip";
    private static final String SYSTEM = "system";
    private static final int TRIES = 2;

    private ChronicleTwoDriver() {}

    /** Puts the driver in place, asks when it is time, and then runs {@code next}. Test launches (chronicle.args) go straight on. */
    static void beforeStart(Activity activity, File runDir, Runnable next) {
        // Test aid, and the only way to these in a test launch: --es chronicle.driver ask or count.
        String aid = activity.getIntent().getStringExtra("chronicle.driver");
        boolean asked = "ask".equals(aid);
        if (activity.getIntent().getStringExtra("chronicle.args") != null && aid == null) {
            next.run();
            return;
        }
        String current = current(runDir);
        // A device that took it for want of a usable driver of its own (ChronicleTwoGraphics) gets a newer one with an update too.
        boolean carried = (tested() || NAME.equals(current)) && unpack(activity, runDir);
        if (!current.isEmpty() && !asked) {
            int tries = tries(runDir);
            if (tries >= TRIES) {
                Log.w(TAG, "driver: " + current + " did not get the game started " + tries + " times; back to the device's");
                write(runDir, "driver-choice.txt", SYSTEM);
                new File(runDir, "driver-start.txt").delete();
                ChronicleTwoGraphics.afterFailure(activity, runDir, () -> tell(activity, next), () -> beforeStart(activity, runDir, next));
                return;
            }
            write(runDir, "driver-start.txt", Integer.toString(tries + 1));
        }
        if (asked || (carried && current.isEmpty() && !answered(activity))) {
            ask(activity, runDir, next);
            return;
        }
        next.run();
    }

    /** Whether the player's game runs with a driver other than the device's. */
    static boolean chosen(File runDir) {
        return !current(runDir).isEmpty();
    }

    /** Whether this build carries the driver, now among those the game offers. */
    static boolean carried(Activity activity, File runDir) {
        return unpack(activity, runDir);
    }

    /** Takes the carried driver from the next start on; that start counts it. */
    static void choose(File runDir) {
        Log.i(TAG, "driver: chose " + NAME + " for want of one that can run the game");
        write(runDir, "driver-choice.txt", NAME);
        new File(runDir, "driver-start.txt").delete();
    }

    /** Only the chip it was tested on: the Snapdragon 8 Gen 2 of the Thor. */
    private static boolean tested() {
        return Build.SOC_MODEL.equals("QCS8550") || Build.SOC_MODEL.equals("SM8550");
    }

    private static boolean answered(Activity activity) {
        return activity.getSharedPreferences("driver", Activity.MODE_PRIVATE).getBoolean("answered", false);
    }

    private static void ask(Activity activity, File runDir, Runnable next) {
        ChronicleTwoPrompts.show(activity, new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("Use the faster graphics driver?")
                .setMessage("Recommended. Turnip is a free, open-source graphics driver, included with this app. On the Thor it keeps "
                        + "the game at a steadier frame rate.\n\nOnly this game uses it: nothing else on your Thor changes, and "
                        + "nothing is downloaded. You can switch at any time in Settings on the lower screen.")
                .setPositiveButton("Use it", (d, w) -> {
                    answer(activity, runDir, NAME);
                    next.run();
                })
                .setNegativeButton("Not now", (d, w) -> {
                    answer(activity, runDir, null);
                    next.run();
                })
                .setCancelable(false)
                .create());
    }

    private static void answer(Activity activity, File runDir, String driver) {
        Log.i(TAG, "driver: " + (driver == null ? "kept the device's" : "chose " + driver));
        activity.getSharedPreferences("driver", Activity.MODE_PRIVATE).edit().putBoolean("answered", true).apply();
        if (driver != null) {
            write(runDir, "driver-choice.txt", driver);
            write(runDir, "driver-start.txt", "1");
        }
    }

    private static void tell(Activity activity, Runnable next) {
        ChronicleTwoPrompts.show(activity, new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("Back to the device's own graphics driver")
                .setMessage("The game closed soon after starting twice with the other graphics driver, so it is using the device's "
                        + "own again. You can change it in Settings on the lower screen.")
                .setPositiveButton("OK", (d, w) -> next.run())
                .setCancelable(false)
                .create());
    }

    private static boolean unpack(Activity activity, File runDir) {
        File target = new File(runDir, "drivers/" + NAME + ".zip");
        try (InputStream in = activity.getAssets().open(ASSET)) {
            if (target.isFile() && target.length() == in.available()) return true;
            target.getParentFile().mkdirs();
            File partial = new File(target.getPath() + ".part");
            Files.copy(in, partial.toPath(), StandardCopyOption.REPLACE_EXISTING);
            return partial.renameTo(target);
        } catch (IOException e) {
            Log.i(TAG, "driver: none carried (" + e.getMessage() + ")"); // a build without build-turnip.sh
            return false;
        }
    }

    /** The driver the next start will use, or an empty string for the device's. */
    private static String current(File runDir) {
        String chosen = read(runDir, "driver-choice.txt");
        if (!chosen.isEmpty()) return chosen.equals(SYSTEM) ? "" : chosen;
        try {
            JSONObject video = new JSONObject(read(runDir, "config.json")).optJSONObject("video");
            return video == null ? "" : video.optString("gpu_driver", "");
        } catch (JSONException e) {
            return ""; // no game started yet
        }
    }

    private static int tries(File runDir) {
        try {
            return Integer.parseInt(read(runDir, "driver-start.txt"));
        } catch (NumberFormatException e) {
            return 0;
        }
    }

    private static String read(File runDir, String name) {
        try {
            return new String(Files.readAllBytes(new File(runDir, name).toPath()), StandardCharsets.UTF_8).trim();
        } catch (IOException e) {
            return "";
        }
    }

    private static void write(File runDir, String name, String text) {
        try {
            Files.write(new File(runDir, name).toPath(), (text + "\n").getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            Log.w(TAG, "driver: could not write " + name, e);
        }
    }
}
