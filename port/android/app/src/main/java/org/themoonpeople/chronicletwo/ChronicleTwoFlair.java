package org.themoonpeople.chronicletwo;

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

    private ChronicleTwoFlair() {}

    static void earn(File runDir, int show, int... earned) {
        try {
            for (int flair : earned) new File(runDir, "flair-" + flair).createNewFile();
            if (show != NONE) Files.write(new File(runDir, "flair-newest").toPath(), String.valueOf(show).getBytes(StandardCharsets.US_ASCII));
        } catch (IOException e) {
            Log.w("ChronicleTwo", "flair: not kept", e);
        }
    }
}
