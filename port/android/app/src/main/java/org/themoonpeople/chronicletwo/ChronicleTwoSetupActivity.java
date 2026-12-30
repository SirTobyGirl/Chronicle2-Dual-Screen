package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * The launcher entry. With current game data it hands straight over to ChronicleTwoActivity; without it (first run,
 * or an update that needs a newer conversion) the player picks their Dark Chronicle (PAL) or Dark Cloud 2 (US) disc
 * image and it is converted here on the Thor: copied into the app's folder (scoped storage gives no path to the
 * original), converted by kazarov's extractor (platform/android_setup.cpp), then the copy is deleted. Nothing is
 * downloaded. The work is ChronicleTwoSetupService's, so it goes on when the player looks at something else; this is
 * its screen.
 *
 * The chosen image is remembered (a persisted read grant) so a later data version re-converts without asking again.
 * These are Thor preferences, kept apart from the game's saves (CLAUDE.md, save portability).
 */
public final class ChronicleTwoSetupActivity extends Activity {
    private static final String TAG = "ChronicleTwo";
    private static final int PICK_IMAGE = 41;
    static final String PREFS = "thor-setup";
    static final String PREF_IMAGE = "disc-image";

    static native boolean nativeDataMissing(String root);

    static native void nativeExtractBegin(String image, String root, int jobs);

    static native String nativeExtractPoll();

    static native String nativeCopyImage(int fd, String target);

    static native long nativeCopied();

    private TextView body;
    private TextView status;
    private ProgressBar progress;
    private Button choose;
    private final android.os.Handler ticks = new android.os.Handler(android.os.Looper.getMainLooper());
    private final Runnable tick = this::tick;
    private boolean watching; // an import to show, whenever this screen is in front

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        ChronicleTwoLights.afterCrash(this, runDir());
        // Before the libraries load: a crash in them must not stop the player from reporting it.
        ChronicleTwoCrashReport.beforeStart(this, runDir(), () -> ChronicleTwoOrigin.check(this, this::startSetup));
    }

    private void startSetup() {
        System.loadLibrary("SDL3");
        System.loadLibrary("main");
        // Opened again while the import goes on, or after it finished without this screen.
        if (ChronicleTwoSetupService.state == ChronicleTwoSetupService.State.RUNNING) {
            buildScreen();
            watching = true;
            watch();
            demo();
            return;
        }
        // Test aid: am start ... --ez chronicle.demo true goes to the waiting room, setup or not.
        if (getIntent().getBooleanExtra("chronicle.demo", false)) {
            demo();
            finish();
            return;
        }
        ChronicleTwoGraphics.check(this, runDir(), this::startOrImport);
    }

    private void startOrImport() {
        if (!nativeDataMissing(dataRoot().getAbsolutePath())) {
            startGame();
            return;
        }
        ChronicleTwoSetupService.clearLeftovers(this);
        buildScreen();
        // Test aid: adb push an image to files/ and am start ... --es chronicle.import_iso <name> converts it in place.
        String local = getIntent().getStringExtra("chronicle.import_iso");
        if (local != null) {
            start(ChronicleTwoSetupService.local(this, new File(runDir(), local), getIntent().getIntExtra("chronicle.import_jobs", 0)));
            return;
        }
        Uri remembered = rememberedImage();
        if (remembered != null) {
            body.setText("This version needs the game data converted again. Using the disc image you chose before.");
            begin(remembered);
        }
    }

    private File runDir() {
        return runDir(this);
    }

    static File runDir(android.content.Context context) {
        File root = context.getExternalFilesDir(null);
        return root != null ? root : context.getFilesDir();
    }

    private File dataRoot() {
        return new File(runDir(), "data");
    }

    /**
     * The face-button colours (white, black or rainbow: glyphs/thor_<choice>.png), chosen once here and changed in
     * Options > Controls > Button colours (port/src/platform/face_buttons.cpp); ChronicleTwoActivity applies them.
     */
    static File faceButtonsFile(File runDir) {
        return new File(runDir, "face-buttons.txt");
    }

    static String faceButtons(File runDir) {
        try {
            String choice = new String(java.nio.file.Files.readAllBytes(faceButtonsFile(runDir).toPath())).trim();
            return choice.isEmpty() ? null : choice;
        } catch (java.io.IOException e) {
            return null;
        }
    }

    private void startGame() {
        if (faceButtons(runDir()) == null) {
            chooseFaceButtons();
            return;
        }
        ChronicleTwoDriver.beforeStart(this, runDir(), this::openGame);
    }

    private void openGame() {
        Intent game = new Intent(getIntent()).setClass(this, ChronicleTwoActivity.class);
        game.addFlags(Intent.FLAG_ACTIVITY_NO_ANIMATION);
        // Test aid: --ez chronicle.restart true takes that way without a conversion.
        if (ChronicleTwoSetupService.state == ChronicleTwoSetupService.State.DONE || getIntent().getBooleanExtra("chronicle.restart", false)) {
            ChronicleTwoRestart.game(this, game);
        } else {
            startActivity(game);
        }
        finish();
        overridePendingTransition(0, 0);
    }

    /**
     * Asks once how the A/B/X/Y prompts should look, matching the player's Thor: white or black buttons, or coloured
     * ones (A red, B yellow, Y green, X blue). Each choice shows the four buttons where they sit on the Thor.
     */
    private void chooseFaceButtons() {
        getWindow().getDecorView().setBackgroundColor(0xff000000);
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setGravity(Gravity.CENTER);
        layout.setBackgroundColor(0xff000000);

        TextView title = new TextView(this);
        title.setText("Which buttons does your Thor have?");
        title.setTextColor(0xffe8b64c);
        title.setTextSize(28);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER);
        layout.addView(title);

        TextView hint = new TextView(this);
        hint.setText("The game's button prompts will match them.");
        hint.setTextColor(0xffaaaaaa);
        hint.setTextSize(16);
        hint.setGravity(Gravity.CENTER);
        hint.setPadding(0, 12, 0, 36);
        layout.addView(hint);

        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER);
        String[][] choices = {{"white", "White"}, {"black", "Black"}, {"rainbow", "Colour"}};
        View first = null;
        for (String[] choice : choices) {
            LinearLayout option = new LinearLayout(this);
            option.setOrientation(LinearLayout.VERTICAL);
            option.setGravity(Gravity.CENTER);
            option.setPadding(36, 28, 36, 28);
            option.setFocusable(true);
            option.setClickable(true);
            android.graphics.drawable.GradientDrawable idle = new android.graphics.drawable.GradientDrawable();
            idle.setColor(0xff1a1a1f);
            idle.setCornerRadius(24);
            idle.setStroke(4, 0xff333340);
            android.graphics.drawable.GradientDrawable focused = new android.graphics.drawable.GradientDrawable();
            focused.setColor(0xff26262e);
            focused.setCornerRadius(24);
            focused.setStroke(6, 0xffe8b64c);
            android.graphics.drawable.StateListDrawable frame = new android.graphics.drawable.StateListDrawable();
            frame.addState(new int[]{android.R.attr.state_focused}, focused);
            frame.addState(new int[]{android.R.attr.state_pressed}, focused);
            frame.addState(new int[]{}, idle);
            option.setBackground(frame);

            android.widget.ImageView preview = new android.widget.ImageView(this);
            preview.setImageBitmap(faceButtonPreview(choice[0]));
            option.addView(preview);
            TextView label = new TextView(this);
            label.setText(choice[1]);
            label.setTextColor(0xffffffff);
            label.setTextSize(20);
            label.setGravity(Gravity.CENTER);
            label.setPadding(0, 16, 0, 0);
            option.addView(label);

            option.setOnClickListener(v -> {
                try (FileOutputStream out = new FileOutputStream(faceButtonsFile(runDir()))) {
                    out.write((choice[0] + "\n").getBytes());
                } catch (java.io.IOException e) {
                    Log.w(TAG, "setup: could not keep the face-button choice", e);
                }
                Log.i(TAG, "setup: face buttons " + choice[0]);
                startGame();
            });
            LinearLayout.LayoutParams spacing = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            spacing.setMargins(28, 0, 28, 0);
            row.addView(option, spacing);
            if (first == null) first = option;
        }
        layout.addView(row);
        setContentView(layout);
        hideSystemBars();
        if (first != null) first.requestFocus();
    }

    /** The four face buttons of one atlas (thor_<style>.png) in the Thor's diamond: X top, Y left, A right, B bottom. */
    private android.graphics.Bitmap faceButtonPreview(String style) {
        int cell = 96;
        android.graphics.Bitmap out = android.graphics.Bitmap.createBitmap(cell * 3, cell * 3,
                android.graphics.Bitmap.Config.ARGB_8888);
        try (InputStream in = getAssets().open("chronicletwo/glyphs/thor_" + style + ".png")) {
            android.graphics.Bitmap atlas = android.graphics.BitmapFactory.decodeStream(in);
            android.graphics.Canvas canvas = new android.graphics.Canvas(out);
            android.graphics.Paint paint = new android.graphics.Paint(android.graphics.Paint.FILTER_BITMAP_FLAG);
            // Atlas rectangles of the Xbox style (glyphs.json): A cross, B circle, X square, Y triangle.
            int[][] glyphs = {{138, 87, 1, 0}, {274, 87, 0, 1}, {2, 87, 2, 1}, {909, 2, 1, 2}};
            for (int[] g : glyphs) {
                canvas.drawBitmap(atlas, new android.graphics.Rect(g[0], g[1], g[0] + 64, g[1] + 64),
                        new android.graphics.Rect(g[2] * cell + 8, g[3] * cell + 8, g[2] * cell + cell - 8,
                                g[3] * cell + cell - 8), paint);
            }
        } catch (java.io.IOException e) {
            Log.w(TAG, "setup: no preview for " + style, e);
        }
        return out;
    }

    private void buildScreen() {
        getWindow().getDecorView().setBackgroundColor(0xff000000);
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setGravity(Gravity.CENTER);
        layout.setPadding(160, 80, 160, 80);
        layout.setBackgroundColor(0xff000000);

        TextView title = new TextView(this);
        title.setText("Dark Chronicle / Dark Cloud 2: game data");
        title.setTextColor(0xffe8b64c);
        title.setTextSize(28);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER);
        layout.addView(title);

        body = new TextView(this);
        body.setText("ChronicleTwo needs your own copy of Dark Chronicle (PAL) or Dark Cloud 2 (US). Put the disc image (.iso) on this "
                + "Thor and choose it below. It is converted once, here on the device; that takes about "
                + "ten minutes. Close other apps first and keep the Thor charging. Nothing is downloaded or uploaded.");
        body.setTextColor(0xffdddddd);
        body.setTextSize(18);
        body.setGravity(Gravity.CENTER);
        body.setPadding(0, 32, 0, 32);
        layout.addView(body);

        choose = new Button(this);
        choose.setText("Choose disc image");
        choose.setTextSize(20);
        choose.setOnClickListener(v -> {
            if (ChronicleTwoSetupService.state == ChronicleTwoSetupService.State.RUNNING) demo(); else pick();
        });
        layout.addView(choose, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT));

        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progress.setMax(1000);
        progress.setVisibility(View.GONE);
        LinearLayout.LayoutParams bar = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 40);
        bar.topMargin = 32;
        layout.addView(progress, bar);

        status = new TextView(this);
        status.setTextColor(0xffaaaaaa);
        status.setTextSize(16);
        status.setGravity(Gravity.CENTER);
        status.setPadding(0, 16, 0, 0);
        layout.addView(status);

        setContentView(layout);
        hideSystemBars();
    }

    /** Edge to edge like the game (CLAUDE.md constraint 7): no status or gesture bar over the setup screens. */
    private void hideSystemBars() {
        androidx.core.view.WindowCompat.setDecorFitsSystemWindows(getWindow(), false);
        androidx.core.view.WindowInsetsControllerCompat bars =
                androidx.core.view.WindowCompat.getInsetsController(getWindow(), getWindow().getDecorView());
        bars.setSystemBarsBehavior(
                androidx.core.view.WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        bars.hide(androidx.core.view.WindowInsetsCompat.Type.systemBars());
    }

    private void pick() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(intent, PICK_IMAGE);
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK_IMAGE || result != RESULT_OK || data == null || data.getData() == null) return;
        Uri image = data.getData();
        try {
            getContentResolver().takePersistableUriPermission(image, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException e) {
            Log.w(TAG, "setup: no lasting grant for " + image);
        }
        begin(image);
    }

    private Uri rememberedImage() {
        String text = getSharedPreferences(PREFS, MODE_PRIVATE).getString(PREF_IMAGE, null);
        if (text == null) return null;
        Uri image = Uri.parse(text);
        for (android.content.UriPermission grant : getContentResolver().getPersistedUriPermissions()) {
            if (grant.getUri().equals(image) && grant.isReadPermission()) return image;
        }
        return null;
    }

    private void begin(Uri image) {
        start(ChronicleTwoSetupService.picked(this, image));
    }

    private void start(Intent service) {
        if (ChronicleTwoSetupService.state == ChronicleTwoSetupService.State.RUNNING) return;
        ChronicleTwoSetupService.begin(this, service);
        watching = true;
        watch();
        // So that a player who does something else meanwhile sees how far it is, and that it is done. It goes on without, too.
        if (checkSelfPermission(android.Manifest.permission.POST_NOTIFICATIONS) != android.content.pm.PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{android.Manifest.permission.POST_NOTIFICATIONS}, 0);
        } else {
            demo();
        }
    }

    @Override
    public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        if (ChronicleTwoSetupService.state == ChronicleTwoSetupService.State.RUNNING) demo(); // whatever the answer
    }

    /** Something to play until it is done (docs/INSTALL_DEMO.md); START there comes back here. */
    private void demo() {
        startActivity(new Intent(this, org.themoonpeople.chronicletwo.demo.ChronicleTwoDemoActivity.class)
                .addFlags(Intent.FLAG_ACTIVITY_NO_ANIMATION | Intent.FLAG_ACTIVITY_SINGLE_TOP));
        overridePendingTransition(0, 0);
    }

    // ---- the import, as ChronicleTwoSetupService tells it ----

    private void watch() {
        ticks.removeCallbacks(tick);
        ticks.post(tick);
    }

    private void tick() {
        switch (ChronicleTwoSetupService.state) {
            case RUNNING:
                getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                choose.setText("Back to the waiting room");
                progress.setVisibility(View.VISIBLE);
                status.setTextColor(0xffaaaaaa);
                status.setText(ChronicleTwoSetupService.text);
                progress.setProgress(Math.round(ChronicleTwoSetupService.whole() * 1000));
                ticks.postDelayed(tick, 500);
                break;
            case FAILED:
                getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                status.setText(ChronicleTwoSetupService.text);
                status.setTextColor(0xffe57373);
                progress.setVisibility(View.GONE);
                choose.setEnabled(true);
                choose.setText("Choose another disc image");
                ChronicleTwoSetupService.seen(this);
                break;
            case DONE:
                ChronicleTwoSetupService.seen(this);
                watching = false;
                startGame();
                break;
            case IDLE:
                break;
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (watching) watch();
    }

    @Override
    protected void onPause() {
        super.onPause();
        // The import goes on without this screen. When it is done the game waits for the player to come back.
        ticks.removeCallbacks(tick);
    }
}
