package org.themoonpeople.chronicletwo;

/** How far the first setup is, for the install demo (demo/ChronicleTwoDemoActivity.java). */
public final class ChronicleTwoSetupStatus {
    public interface Reader {
        /** part is negative when no setup is going on. */
        void status(float part, String text, boolean done);
    }

    /** The setup's own log: how many lines there have been, and one of the last ones. */
    public static int logged() {
        return ChronicleTwoSetupService.logged;
    }

    public static String line(int number) {
        return ChronicleTwoSetupService.line(number);
    }

    /** Since it began. */
    public static float seconds() {
        return (android.os.SystemClock.elapsedRealtime() - ChronicleTwoSetupService.began) / 1000f;
    }

    public static boolean failed() {
        return ChronicleTwoSetupService.state == ChronicleTwoSetupService.State.FAILED;
    }

    private ChronicleTwoSetupStatus() {
    }

    public static void read(Reader reader) {
        float part = ChronicleTwoSetupService.whole();
        ChronicleTwoSetupService.State state = ChronicleTwoSetupService.state;
        if (state == ChronicleTwoSetupService.State.RUNNING) {
            reader.status(part, String.format(java.util.Locale.ROOT, "SETTING UP: %.2f%%", part * 100), false);
        } else if (state == ChronicleTwoSetupService.State.DONE) {
            reader.status(1, "YOUR GAME IS READY! START TO PLAY IT", true);
        } else if (state == ChronicleTwoSetupService.State.FAILED) {
            reader.status(part, "SETUP STOPPED. START TO SEE WHY", true);
        } else {
            reader.status(-1, "", false);
        }
    }
}
