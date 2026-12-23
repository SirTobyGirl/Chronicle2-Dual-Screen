package org.themoonpeople.chronicletwo;

/** How far the first setup is, for the install demo (demo/ChronicleTwoDemoActivity.java). */
public final class ChronicleTwoSetupStatus {
    public interface Reader {
        /** part is negative when no setup is going on. */
        void status(float part, String text, boolean done);
    }

    private ChronicleTwoSetupStatus() {
    }

    public static void read(Reader reader) {
        float part = ChronicleTwoSetupService.whole();
        ChronicleTwoSetupService.State state = ChronicleTwoSetupService.state;
        if (state == ChronicleTwoSetupService.State.RUNNING) {
            reader.status(part, "SETTING UP: " + Math.round(part * 100) + "%", false);
        } else if (state == ChronicleTwoSetupService.State.DONE) {
            reader.status(1, "YOUR GAME IS READY! START TO PLAY IT", true);
        } else if (state == ChronicleTwoSetupService.State.FAILED) {
            reader.status(part, "SETUP STOPPED. START TO SEE WHY", true);
        } else {
            reader.status(-1, "", false);
        }
    }
}
