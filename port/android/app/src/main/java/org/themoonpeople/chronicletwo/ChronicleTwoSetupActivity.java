package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.os.StatFs;
import android.provider.OpenableColumns;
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
 * or an update that needs a newer conversion) the player picks their Dark Chronicle (PAL) disc image and it is
 * converted here on the Thor: copied into the app's folder (scoped storage gives no path to the original), converted
 * by kazarov's extractor (platform/android_setup.cpp), then the copy is deleted. Nothing is downloaded.
 *
 * The chosen image is remembered (a persisted read grant) so a later data version re-converts without asking again.
 * These are Thor preferences, kept apart from the game's saves (CLAUDE.md, save portability).
 */
public final class ChronicleTwoSetupActivity extends Activity {
    private static final String TAG = "ChronicleTwo";
    private static final int PICK_IMAGE = 41;
    private static final String PREFS = "thor-setup";
    private static final String PREF_IMAGE = "disc-image";
    /** Room for the converted data (about 3.8 GB) and the extractor's scratch, beyond the copied image. */
    private static final long WORK_SPACE = 6L << 30;

    static native boolean nativeDataMissing(String root);

    static native void nativeExtractBegin(String image, String root, int jobs);

    static native String nativeExtractPoll();

    static native String nativeCopyImage(int fd, String target);

    static native long nativeCopied();

    private TextView body;
    private TextView status;
    private ProgressBar progress;
    private Button choose;
    private volatile boolean working;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        System.loadLibrary("SDL3");
        System.loadLibrary("main");
        if (!nativeDataMissing(dataRoot().getAbsolutePath())) {
            startGame();
            return;
        }
        buildScreen();
        // Test aid: adb push an image to files/ and am start ... --es chronicle.import_iso <name> converts it in place.
        String local = getIntent().getStringExtra("chronicle.import_iso");
        if (local != null) {
            File image = new File(runDir(), local);
            working = true;
            choose.setEnabled(false);
            progress.setVisibility(View.VISIBLE);
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            new Thread(() -> convert(image, null), "disc-import").start();
            return;
        }
        Uri remembered = rememberedImage();
        if (remembered != null) {
            body.setText("This version needs the game data converted again. Using the disc image you chose before.");
            begin(remembered);
        }
    }

    private File runDir() {
        File root = getExternalFilesDir(null);
        return root != null ? root : getFilesDir();
    }

    private File dataRoot() {
        return new File(runDir(), "data");
    }

    private void startGame() {
        Intent game = new Intent(getIntent()).setClass(this, ChronicleTwoActivity.class);
        game.addFlags(Intent.FLAG_ACTIVITY_NO_ANIMATION);
        startActivity(game);
        finish();
        overridePendingTransition(0, 0);
    }

    private void buildScreen() {
        getWindow().getDecorView().setBackgroundColor(0xff000000);
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setGravity(Gravity.CENTER);
        layout.setPadding(160, 80, 160, 80);
        layout.setBackgroundColor(0xff000000);

        TextView title = new TextView(this);
        title.setText("Dark Chronicle: game data");
        title.setTextColor(0xffe8b64c);
        title.setTextSize(28);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER);
        layout.addView(title);

        body = new TextView(this);
        body.setText("ChronicleTwo needs your own copy of Dark Chronicle (PAL). Put the disc image (.iso) on this "
                + "Thor and choose it below. It is converted once, here on the device; that takes a while, so keep "
                + "the app open and the Thor charging. Nothing is downloaded or uploaded.");
        body.setTextColor(0xffdddddd);
        body.setTextSize(18);
        body.setGravity(Gravity.CENTER);
        body.setPadding(0, 32, 0, 32);
        layout.addView(body);

        choose = new Button(this);
        choose.setText("Choose disc image");
        choose.setTextSize(20);
        choose.setOnClickListener(v -> pick());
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
        // Edge to edge like the game (CLAUDE.md constraint 7): no status or gesture bar over the setup screen.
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
        if (working) return;
        working = true;
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        choose.setEnabled(false);
        progress.setVisibility(View.VISIBLE);
        Thread thread = new Thread(() -> run(image), "disc-import");
        thread.start();
    }

    private void run(Uri image) {
        File copy = new File(runDir(), "disc-import.iso");
        try {
            long size = imageSize(image);
            long free = new StatFs(runDir().getAbsolutePath()).getAvailableBytes();
            if (size > 0 && free < size + WORK_SPACE) {
                fail(String.format("Not enough free space: the conversion needs about %.1f GB, the Thor has %.1f GB "
                        + "free.", (size + WORK_SPACE) / 1e9, free / 1e9));
                return;
            }
            copyImage(image, copy, size);
            convert(copy, image);
        } catch (Exception e) {
            Log.e(TAG, "setup: import failed", e);
            fail("The import failed: " + e.getMessage());
        } finally {
            copy.delete();
            deleteTree(new File(getCacheDir(), "kazarov"));
        }
    }

    /** Converts the image at a path; image is the picked document to remember, or null for the test aid. */
    private void convert(File copy, Uri image) {
        try {
            // The gameplay seed sits where the finished data.zip will go; the extractor reads it first, then
            // replaces it with the converted archive.
            File data = new File(runDir(), "data.zip");
            try (InputStream in = getAssets().open("chronicletwo/seed/data.zip");
                 OutputStream out = new FileOutputStream(data)) {
                in.transferTo(out);
            }
            new File(runDir(), "data.json").delete();
            File scratch = new File(getCacheDir(), "kazarov");
            scratch.mkdirs();
            android.system.Os.setenv("TMPDIR", scratch.getAbsolutePath(), true);

            long start = System.currentTimeMillis();
            String lastStage = "";
            // Test aid: --ei chronicle.import_jobs N (0 = the default, two workers).
            nativeExtractBegin(copy.getAbsolutePath(), dataRoot().getAbsolutePath(),
                    getIntent().getIntExtra("chronicle.import_jobs", 0));
            while (true) {
                Thread.sleep(500);
                String[] answer = nativeExtractPoll().split("\t", 3);
                if (answer[0].equals("running")) {
                    float fraction = answer.length > 1 ? Float.parseFloat(answer[1]) : 0;
                    String stage = answer.length > 2 ? answer[2] : "";
                    if (!stage.equals(lastStage)) {
                        Log.i(TAG, "setup: stage " + stage + " at " + (System.currentTimeMillis() - start) / 1000 + " s");
                        lastStage = stage;
                    }
                    long seconds = (System.currentTimeMillis() - start) / 1000;
                    show("Converting: " + stage + "  (" + Math.round(fraction * 100) + "%, "
                            + seconds / 60 + " min " + seconds % 60 + " s)", fraction);
                    continue;
                }
                if (answer[0].equals("done")) break;
                fail("The conversion stopped: " + (answer.length > 1 ? answer[1] : answer[0])
                        + "\nIs this the PAL disc of Dark Chronicle?");
                return;
            }
            if (image != null) {
                getSharedPreferences(PREFS, MODE_PRIVATE).edit().putString(PREF_IMAGE, image.toString()).apply();
            }
            Log.i(TAG, "setup: game data ready after " + (System.currentTimeMillis() - start) / 1000 + " s");
            runOnUiThread(this::startGame);
        } catch (Exception e) {
            Log.e(TAG, "setup: conversion failed", e);
            fail("The conversion failed: " + e.getMessage());
        }
    }

    private long imageSize(Uri image) {
        try (android.database.Cursor cursor = getContentResolver().query(image,
                new String[]{OpenableColumns.SIZE}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0)) return cursor.getLong(0);
        }
        return -1;
    }

    /** Copies the image natively (platform/android_setup.cpp keeps it out of the page cache), showing progress. */
    private void copyImage(Uri image, File copy, long size) throws Exception {
        try (android.os.ParcelFileDescriptor source = getContentResolver().openFileDescriptor(image, "r")) {
            if (source == null) throw new java.io.IOException("the disc image could not be opened");
            final String[] failure = new String[1];
            Thread worker = new Thread(() -> failure[0] = nativeCopyImage(source.getFd(), copy.getAbsolutePath()));
            worker.start();
            while (worker.isAlive()) {
                worker.join(500);
                long done = nativeCopied();
                show(String.format("Reading the disc image: %.1f of %.1f GB", done / 1e9, size / 1e9),
                        size > 0 ? (float) done / size : 0);
            }
            if (failure[0] != null && !failure[0].isEmpty()) throw new java.io.IOException(failure[0]);
        }
    }

    private void show(String text, float fraction) {
        runOnUiThread(() -> {
            status.setText(text);
            progress.setProgress(Math.round(fraction * 1000));
        });
    }

    private void fail(String text) {
        working = false;
        runOnUiThread(() -> {
            getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            status.setText(text);
            status.setTextColor(0xffe57373);
            progress.setVisibility(View.GONE);
            choose.setEnabled(true);
            choose.setText("Choose another disc image");
        });
    }

    private static void deleteTree(File file) {
        File[] children = file.listFiles();
        if (children != null) for (File child : children) deleteTree(child);
        file.delete();
    }
}
