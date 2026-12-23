package org.themoonpeople.chronicletwo;

import android.content.Context;
import android.graphics.Color;
import android.provider.Settings;
import android.util.Log;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/**
 * The Thor's stick lights: reads the player's own colours, on/off and brightness as AYN's settings keep them, for the game to start from
 * (platform/thor_lights.cpp), and puts them back when the game is left. After a crash nobody did: the marker file lights-in-use is then
 * still there at the next start, and they are put back first. If the settings cannot be read the lights are left alone.
 */
final class ChronicleTwoLights {
    private static final String TAG = "ChronicleTwo";
    private static final String LEFT = "/sys/class/sn3112l/led/brightness";
    private static final String RIGHT = "/sys/class/sn3112r/led/brightness";

    private ChronicleTwoLights() {}

    private static native void nativeStart(int left, int right, boolean leftOn, boolean rightOn, float brightness);

    private static native void nativeStop();

    /** The player's own: colours as 0xRRGGBB, which rings are on, brightness from 0 to 1. */
    private static final class Own {
        int left;
        int right;
        boolean leftOn;
        boolean rightOn;
        float brightness;
    }

    private static Own read(Context context) {
        if (!new File(LEFT).canWrite() || !new File(RIGHT).canWrite()) return null;
        try {
            String colours = Settings.System.getString(context.getContentResolver(), "joystick_led_light_picker_color");
            String on = Settings.System.getString(context.getContentResolver(), "joystick_light_enabled");
            float brightness = Settings.System.getFloat(context.getContentResolver(), "led_light_brightness_percent", 1.0f);
            if (colours == null || on == null) return null;
            String[] colour = colours.split(",");
            String[] lit = on.split(",");
            if (colour.length < 2 || lit.length < 2) return null;
            Own own = new Own();
            own.left = Color.parseColor(colour[0].trim()) & 0xffffff;
            own.right = Color.parseColor(colour[1].trim()) & 0xffffff;
            own.leftOn = lit[0].trim().equals("1");
            own.rightOn = lit[1].trim().equals("1");
            own.brightness = brightness;
            return own;
        } catch (RuntimeException e) {
            Log.w(TAG, "lights: the player's own colours cannot be read, so they are left alone", e);
            return null;
        }
    }

    static void resume(Context context, File runDir) {
        Own own = read(context);
        if (own == null) return;
        try {
            Files.write(new File(runDir, "lights-in-use").toPath(), new byte[0]);
        } catch (IOException e) {
            return; // without the marker a crash would leave them
        }
        nativeStart(own.left, own.right, own.leftOn, own.rightOn, own.brightness);
    }

    static void pause(File runDir) {
        nativeStop();
        new File(runDir, "lights-in-use").delete();
    }

    /** At start: puts back what a crash left. */
    static void afterCrash(Context context, File runDir) {
        File marker = new File(runDir, "lights-in-use");
        if (!marker.exists()) return;
        Own own = read(context);
        if (own != null) {
            if (own.leftOn) put(LEFT, own.left, own.brightness);
            if (own.rightOn) put(RIGHT, own.right, own.brightness);
            Log.i(TAG, "lights: put back after the last session");
        }
        marker.delete();
    }

    private static void put(String file, int colour, float brightness) {
        String text = "1-" + (int) (Color.red(colour) * brightness) + ":" + (int) (Color.green(colour) * brightness) + ":"
                + (int) (Color.blue(colour) * brightness);
        try (java.io.FileOutputStream out = new java.io.FileOutputStream(file)) {
            out.write(text.getBytes(StandardCharsets.US_ASCII));
        } catch (IOException e) {
            Log.w(TAG, "lights: " + file + " did not take " + text);
        }
    }
}
