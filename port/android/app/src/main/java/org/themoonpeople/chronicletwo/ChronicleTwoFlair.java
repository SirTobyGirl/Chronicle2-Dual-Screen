package org.themoonpeople.chronicletwo;

import android.content.Context;
import android.content.pm.PackageManager;
import android.util.Log;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/**
 * The marks a player can show beside their name online (port/src/online_words.hpp has the numbers). They are files in the
 * run directory, known to this device only: flair-N for each one earned, and flair-newest with the one to show until the
 * player picks another on the bottom screen.
 */
final class ChronicleTwoFlair {
    static final int NONE = 0; // earned without a change of what shows
    static final int BUG_HUNTER = 1;
    static final int THUMBS_UP = 2;
    static final int THUMBS_DOWN = 3;
    static final int HANDY_STICK = 5; // 4 is the diamond, which the game gives

    private static final String ICO = "io.github.sirtobygirl.ico"; // also under <queries> in the manifest

    private ChronicleTwoFlair() {}

    /** Having ICO Dual Screen on the same device earns its stick. Kept when that goes again, as the others are. */
    static void lookForIco(Context context, File runDir) {
        if (new File(runDir, "flair-" + HANDY_STICK).exists()) return;
        try {
            context.getPackageManager().getPackageInfo(ICO, 0);
        } catch (PackageManager.NameNotFoundException e) {
            return;
        }
        earn(runDir, HANDY_STICK, HANDY_STICK);
        Log.i("ChronicleTwo", "flair: ICO Dual Screen is here");
    }

    static void earn(File runDir, int show, int... earned) {
        try {
            for (int flair : earned) new File(runDir, "flair-" + flair).createNewFile();
            if (show != NONE) Files.write(new File(runDir, "flair-newest").toPath(), String.valueOf(show).getBytes(StandardCharsets.US_ASCII));
        } catch (IOException e) {
            Log.w("ChronicleTwo", "flair: not kept", e);
        }
    }
}
