package org.themoonpeople.chronicletwo;

import android.os.Bundle;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.core.view.WindowInsetsControllerCompat;
import org.libsdl.app.SDLActivity;

/**
 * Hosts the game through SDL. Immersive fullscreen is re-applied on every resume and focus change so the top screen
 * stays edge to edge however the activity was launched (CLAUDE.md constraint 7, the Cocoon gray bar).
 */
public final class ChronicleTwoActivity extends SDLActivity {
    private ChronicleTwoSecondScreen secondScreen;
    private ChronicleTwoSaveSync saveSync;

    /** The second display's surface for the renderer (null when it goes away): see ChronicleTwoSecondScreen. */
    static native void nativeSecondSurface(android.view.Surface surface);
    /** How much of the top screen's width the lower one spans, 0 to 1; 0 when the displays do not say. */
    static native void nativeSecondShare(float share);

    /** A touch on the second display, for the lower-screen panel (action is a MotionEvent action). */
    static native void nativeSecondTouch(int action, float x, float y, int width, int height);

    @Override
    protected void onCreate(Bundle state) {
        Window window = getWindow();
        WindowCompat.setDecorFitsSystemWindows(window, false);
        window.getAttributes().layoutInDisplayCutoutMode =
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        unpackGameFiles();
        applyFaceButtons();
        // Saves from the chosen sync folder are in place before the game starts, so it loads the newest.
        saveSync = new ChronicleTwoSaveSync(this, runDir());
        saveSync.syncBeforeStart(25);
        super.onCreate(state);
        window.getDecorView().setBackgroundColor(0xff000000);
        applyImmersive();
        secondScreen = new ChronicleTwoSecondScreen(this);
        // Test aid: am start ... --ez chronicle.pick_sync true opens the save sync folder picker.
        if (getIntent().getBooleanExtra("chronicle.pick_sync", false)) saveSync.pick();
        // Looks for a newer APK on the fork's GitHub releases and installs it at the title screen.
        new ChronicleTwoUpdater(this, runDir()).start();
        // From the 5th launch on: "Enjoying the app?" (ChronicleTwoPrompts).
        ChronicleTwoPrompts.countLaunch(this, runDir());
    }

    @Override
    protected void onResume() {
        super.onResume();
        applyImmersive();
        if (secondScreen != null) secondScreen.start();
        if (saveSync != null) saveSync.startPolling();
        ChronicleTwoLights.resume(this, runDir());
        ChronicleTwoFlair.lookForGames(this, runDir()); // here, as it may have been installed in between
    }

    @Override
    protected void onPause() {
        ChronicleTwoLights.pause(runDir());
        if (secondScreen != null) secondScreen.stop();
        if (saveSync != null) saveSync.stopPolling();
        super.onPause();
    }

    // The settings page's save sync rows call these from the game thread (platform/save_sync.cpp).
    public String saveSyncStatus() {
        return saveSync != null ? saveSync.status() : "Off";
    }

    public String saveSyncState() {
        return saveSync != null ? saveSync.state() : "off";
    }

    public String saveSyncFolder() {
        return saveSync != null ? saveSync.folder() : "";
    }

    public void saveSyncPick() {
        if (saveSync.askToPick()) runOnUiThread(() -> saveSync.pick());
    }

    public void saveSyncClear() {
        saveSync.clear();
    }

    public void saveSyncNow() {
        saveSync.syncAsync();
    }

    /** Extras > Replay Install Demo (platform/install_demo.cpp), from the game thread. */
    public void installDemo() {
        runOnUiThread(() -> startActivity(new android.content.Intent(this, org.themoonpeople.chronicletwo.demo.ChronicleTwoDemoActivity.class)));
    }

    @Override
    protected void onActivityResult(int request, int result, android.content.Intent data) {
        if (saveSync == null || !saveSync.onResult(request, result, data)) super.onActivityResult(request, result, data);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) applyImmersive();
    }

    private java.io.File runDir() {
        java.io.File root = getExternalFilesDir(null);
        return root != null ? root : getFilesDir();
    }

    /**
     * Unpacks the scripts, glyphs and fonts the APK carries (assets/chronicletwo) beside the game data, again after
     * each install or update, and tells the native side where they are (it looks beside "the executable").
     */
    private void unpackGameFiles() {
        java.io.File root = runDir();
        try {
            android.system.Os.setenv("KZ_ANDROID_RESOURCE_DIR", root.getAbsolutePath(), true);
            long stamp = getPackageManager().getPackageInfo(getPackageName(), 0).lastUpdateTime;
            java.io.File marker = new java.io.File(root, ".unpacked-stamp");
            if (marker.isFile() && Long.toString(stamp).equals(new String(
                    java.nio.file.Files.readAllBytes(marker.toPath()), java.nio.charset.StandardCharsets.UTF_8))) {
                return;
            }
            for (String dir : new String[]{"scripts", "glyphs", "fonts"}) {
                deleteTree(new java.io.File(root, dir));
                copyAssetTree("chronicletwo/" + dir, new java.io.File(root, dir));
            }
            java.nio.file.Files.write(marker.toPath(), Long.toString(stamp).getBytes(java.nio.charset.StandardCharsets.UTF_8));
        } catch (Exception e) {
            android.util.Log.e("ChronicleTwo", "could not unpack the game files", e);
        }
    }

    /**
     * Draws the A/B/X/Y prompts in the colours chosen on the first-start screen: the game uses the Xbox style on the
     * Thor (its caps read A, B, X, Y like an Xbox pad's), so the chosen atlas is copied over glyphs/xbox.png.
     */
    private void applyFaceButtons() {
        String style = ChronicleTwoSetupActivity.faceButtons(runDir());
        if (style == null) return;
        java.io.File glyphs = new java.io.File(runDir(), "glyphs");
        java.io.File chosen = new java.io.File(glyphs, "thor_" + style + ".png");
        try {
            if (chosen.isFile()) {
                java.nio.file.Files.copy(chosen.toPath(), new java.io.File(glyphs, "xbox.png").toPath(),
                        java.nio.file.StandardCopyOption.REPLACE_EXISTING);
            }
        } catch (java.io.IOException e) {
            android.util.Log.w("ChronicleTwo", "could not apply the face-button colours", e);
        }
    }

    private void copyAssetTree(String asset, java.io.File target) throws java.io.IOException {
        String[] children = getAssets().list(asset);
        if (children != null && children.length > 0) {
            target.mkdirs();
            for (String child : children) copyAssetTree(asset + "/" + child, new java.io.File(target, child));
            return;
        }
        try (java.io.InputStream in = getAssets().open(asset);
             java.io.OutputStream out = new java.io.FileOutputStream(target)) {
            byte[] buffer = new byte[64 * 1024];
            int n;
            while ((n = in.read(buffer)) > 0) out.write(buffer, 0, n);
        }
    }

    private static void deleteTree(java.io.File file) {
        java.io.File[] children = file.listFiles();
        if (children != null) for (java.io.File child : children) deleteTree(child);
        file.delete();
    }

    /**
     * The game root: data.zip, data.json and saves/ live in the app's external files directory, which adb and file
     * managers reach, laid out as the PC port's run directory so saves copy across unchanged.
     */
    @Override
    protected String[] getArguments() {
        java.io.File root = runDir();
        // Test hook: adb shell am start -n .../.ChronicleTwoActivity --es chronicle.args "--jump dungeon:1 --fast-load"
        String extra = getIntent().getStringExtra("chronicle.args");
        java.util.ArrayList<String> args = new java.util.ArrayList<>();
        args.add("--run-dir");
        args.add(root.getAbsolutePath());
        if (extra != null && !extra.trim().isEmpty()) args.addAll(java.util.Arrays.asList(extra.trim().split("\\s+")));
        return args.toArray(new String[0]);
    }

    private void applyImmersive() {
        Window window = getWindow();
        WindowInsetsControllerCompat controller = WindowCompat.getInsetsController(window, window.getDecorView());
        controller.setSystemBarsBehavior(WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        controller.hide(WindowInsetsCompat.Type.systemBars());
    }
}
