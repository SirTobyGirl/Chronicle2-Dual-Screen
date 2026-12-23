package org.themoonpeople.chronicletwo;

import android.content.Context;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/** The install demo's way to the hub (docs/INSTALL_DEMO.md): the towns' connection, while no town has it, and the player's own mark and key. */
public final class ChronicleTwoDemoLink {
    /** Called on the connection's thread. */
    public interface Sink {
        void message(byte[] data);

        void lost();
    }

    private ChronicleTwoDemoLink() {
    }

    /** Whether this build has a hub at all. */
    public static boolean exists() {
        return !BuildConfig.HUB_URL.isEmpty();
    }

    public static void start(Context context, byte[] hello, Sink sink) {
        // As for the towns (online_hub.cpp), a file can name another hub, to test.
        String address = read(context, "online-hub-test").trim();
        ChronicleTwoHub.start(address.isEmpty() ? BuildConfig.HUB_URL : address, hello, sink);
    }

    public static void stop() {
        ChronicleTwoHub.stop();
    }

    public static void send(byte[] message) {
        ChronicleTwoHub.send(message);
    }

    /** Called while the demo runs: without it the connection closes after half a minute. */
    public static void beat() {
        ChronicleTwoHub.beat();
    }

    /** Whether the player has turned Online Features off in the game. */
    public static boolean turnedOff(Context context) {
        return setting(context, "online").equals("off");
    }

    /** The mark beside the name, as thor_settings::OnlineFlair picks it. */
    public static int flair(Context context) {
        String picked = setting(context, "flair");
        if (picked.isEmpty()) picked = read(context, "flair-newest").trim();
        try {
            int flair = Integer.parseInt(picked);
            return flair > 0 && flair < 16 && new File(ChronicleTwoSetupActivity.runDir(context), "flair-" + flair).exists() ? flair : 0;
        } catch (NumberFormatException e) {
            return 0;
        }
    }

    /** The secret of someone with a name of their own; nothing for everyone else. Never logged. */
    public static byte[] key(Context context) {
        String text = setting(context, "online_key");
        if (!text.matches("[0-9a-f]{32}")) return new byte[0];
        byte[] key = new byte[16];
        for (int i = 0; i < key.length; i++) key[i] = (byte) Integer.parseInt(text.substring(2 * i, 2 * i + 2), 16);
        return key;
    }

    private static String setting(Context context, String name) {
        for (String line : read(context, "thor-settings.txt").split("\n")) {
            if (line.startsWith(name + "=")) return line.substring(name.length() + 1).trim();
        }
        return "";
    }

    private static String read(Context context, String file) {
        try {
            return new String(Files.readAllBytes(new File(ChronicleTwoSetupActivity.runDir(context), file).toPath()), StandardCharsets.UTF_8);
        } catch (IOException e) {
            return "";
        }
    }
}
