package org.themoonpeople.chronicletwo;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.net.Uri;
import android.os.IBinder;
import android.os.PowerManager;
import android.os.StatFs;
import android.provider.OpenableColumns;
import android.util.Log;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * Copies and converts the player's disc image (ChronicleTwoSetupActivity.java, its screen). A foreground service, with a notification
 * that shows how far it is, because it takes about ten minutes: without one Android may end the app as soon as the player looks at
 * something else, and the Thor sleeps when its power button is pressed. One import at a time; its state is static, as the screen can be
 * closed and opened again meanwhile.
 */
public final class ChronicleTwoSetupService extends Service {
    enum State { IDLE, RUNNING, FAILED, DONE }

    static volatile State state = State.IDLE;
    static volatile String text = "";
    static volatile float fraction;

    /** What it does, line by line, for the wall of the install demo: the newest is line logged - 1, and the last of them are kept. */
    static final int LOG = 64;
    private static final String[] LOG_LINES = new String[LOG];
    static volatile int logged;
    static volatile long began;

    static synchronized String line(int number) {
        return LOG_LINES[number % LOG];
    }

    private static synchronized void log(String line) {
        LOG_LINES[logged % LOG] = line;
        logged++;
    }

    private static final String TAG = "ChronicleTwo";
    private static final String CHANNEL = "setup";
    private static final int PROGRESS = 1;
    private static final int RESULT = 2;
    private static final String ISO = "iso";
    private static final String JOBS = "jobs";
    private static final long LONGEST_MS = 60L * 60 * 1000;
    /** Room for the converted data (about 3.8 GB) and the extractor's scratch, beyond the copied image. */
    private static final long WORK_SPACE = 6L << 30;

    private PowerManager.WakeLock awake;
    private long notified;
    private String notedStep = "";
    private long noted;

    // The extractor counts its work, not its time: half of the time it is under a third, and then it jumps by a sixth. These pairs are what
    // it said and how much of the time had gone, on a Thor (docs/INSTALL_DEMO.md, 2026-12-23), so that the number keeps an even pace.
    private static final float[] SAID = {0, 0.030f, 0.050f, 0.107f, 0.130f, 0.164f, 0.181f, 0.209f, 0.265f, 0.334f, 0.409f, 0.451f, 0.638f, 0.714f, 0.826f, 0.860f, 0.871f, 0.905f, 0.944f, 1};
    private static final float[] GONE = {0, 0.014f, 0.035f, 0.094f, 0.192f, 0.290f, 0.364f, 0.442f, 0.481f, 0.540f, 0.601f, 0.640f, 0.659f, 0.679f, 0.836f, 0.855f, 0.894f, 0.973f, 0.990f, 1};
    private static final float COPY = 0.08f; // the copy's part of the whole

    private static volatile boolean converting;

    static float time(float said) {
        for (int i = 1; i < SAID.length; i++) {
            if (said <= SAID[i]) return GONE[i - 1] + (GONE[i] - GONE[i - 1]) * (said - SAID[i - 1]) / (SAID[i] - SAID[i - 1]);
        }
        return 1;
    }

    /** How far it is as one number. */
    static float whole() {
        return converting ? COPY + (1 - COPY) * time(fraction) : COPY * fraction;
    }

    static Intent picked(Context context, Uri image) {
        return new Intent(context, ChronicleTwoSetupService.class).setData(image);
    }

    /** Test aid: an image already in the app's folder, converted where it is. */
    static Intent local(Context context, File image, int jobs) {
        return new Intent(context, ChronicleTwoSetupService.class).putExtra(ISO, image.getAbsolutePath()).putExtra(JOBS, jobs);
    }

    static void begin(Context context, Intent service) {
        state = State.RUNNING;
        logged = 0;
        began = android.os.SystemClock.elapsedRealtime();
        log("> CHRONICLETWO FIRST SETUP");
        log("> YOUR DISC STAYS ON THIS THOR");
        text = "Starting";
        fraction = 0;
        converting = false;
        seen(context);
        context.startForegroundService(service);
    }

    /** The player has seen how it ended: no need for the notification. */
    static void seen(Context context) {
        context.getSystemService(NotificationManager.class).cancel(RESULT);
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int id) {
        NotificationManager notes = getSystemService(NotificationManager.class);
        notes.createNotificationChannel(new NotificationChannel(CHANNEL, "Game setup", NotificationManager.IMPORTANCE_LOW));
        startForeground(PROGRESS, notification("Setting up Dark Chronicle", text, true), ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        if (awake != null || intent == null) return START_NOT_STICKY;
        awake = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "ChronicleTwo:setup");
        awake.acquire(LONGEST_MS);
        String iso = intent.getStringExtra(ISO);
        Uri image = intent.getData();
        int jobs = intent.getIntExtra(JOBS, 0);
        new Thread(() -> {
            if (iso != null) {
                convert(new File(iso), null, jobs);
            } else {
                run(image);
            }
            getMainExecutor().execute(this::end);
        }, "disc-import").start();
        return START_NOT_STICKY;
    }

    private void end() {
        if (awake.isHeld()) awake.release();
        awake = null;
        stopForeground(STOP_FOREGROUND_REMOVE);
        stopSelf();
    }

    private Notification notification(String title, String line, boolean running) {
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, ChronicleTwoSetupActivity.class)
                .setAction(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK), PendingIntent.FLAG_IMMUTABLE);
        Notification.Builder builder = new Notification.Builder(this, CHANNEL)
                .setSmallIcon(running ? android.R.drawable.stat_sys_download : android.R.drawable.stat_sys_download_done)
                .setContentTitle(title).setContentText(line).setContentIntent(open)
                .setOnlyAlertOnce(true).setOngoing(running).setAutoCancel(!running);
        if (running) builder.setProgress(1000, Math.round(whole() * 1000), false);
        return builder.build();
    }

    private void show(String line, float done) {
        note(line);
        text = line;
        fraction = done;
        long now = System.currentTimeMillis();
        if (now - notified < 2000) return;
        notified = now;
        getSystemService(NotificationManager.class).notify(PROGRESS, notification("Setting up Dark Chronicle", line, true));
    }

    private void fail(String line) {
        note("stopped: " + line.replace('\n', ' '));
        finish(State.FAILED, "Setup stopped", line);
    }

    private void finish(State ended, String title, String line) {
        text = line;
        state = ended;
        getSystemService(NotificationManager.class).notify(RESULT, notification(title, line, false));
    }

    private File runDir() {
        return ChronicleTwoSetupActivity.runDir(this);
    }

    /** What a setup that was ended halfway left behind: the copied image and the extractor's work, gigabytes of it. */
    static void clearLeftovers(Context context) {
        File runDir = ChronicleTwoSetupActivity.runDir(context);
        new File(runDir, "disc-import.iso").delete();
        deleteTree(new File(context.getCacheDir(), "kazarov"));
        File[] stages = runDir.listFiles((dir, name) -> name.startsWith(".dc2data-stage-"));
        if (stages != null) for (File stage : stages) deleteTree(stage);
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
            convert(copy, image, 0);
        } catch (Exception e) {
            Log.e(TAG, "setup: import failed", e);
            fail("The import failed: " + e.getMessage());
        } finally {
            copy.delete();
            deleteTree(new File(getCacheDir(), "kazarov"));
        }
    }

    /** Converts the image at a path; image is the picked document to remember, or null for the test aid. */
    private void convert(File copy, Uri image, int jobs) {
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

            fraction = 0;
            converting = true;
            long start = System.currentTimeMillis();
            String lastStage = "";
            String newest = "";
            // Test aid: --ei chronicle.import_jobs N (0 = the default, one worker).
            ChronicleTwoSetupActivity.nativeExtractBegin(copy.getAbsolutePath(), new File(runDir(), "data").getAbsolutePath(), jobs);
            while (true) {
                Thread.sleep(250);
                String[] answer = ChronicleTwoSetupActivity.nativeExtractPoll().split("\t", 5);
                if (answer[0].equals("running")) {
                    float fraction = answer.length > 1 ? Float.parseFloat(answer[1]) : 0;
                    String stage = answer.length > 2 ? answer[2] : "";
                    if (!stage.equals(lastStage)) {
                        Log.i(TAG, "setup: stage " + stage + " at " + (System.currentTimeMillis() - start) / 1000 + " s");
                        lastStage = stage;
                        log("> " + stage.replace("…", ""));
                    }
                    if (answer.length > 4 && !answer[4].isEmpty() && !answer[4].equals(newest)) {
                        newest = answer[4];
                        log(answer[3] + "  " + newest);
                    }
                    long seconds = (System.currentTimeMillis() - start) / 1000;
                    show("Converting: " + stage + String.format(java.util.Locale.ROOT, "  (%.2f%%, ", 100 * (COPY + (1 - COPY) * time(fraction)))
                            + seconds / 60 + " min " + seconds % 60 + " s)", fraction);
                    continue;
                }
                if (answer[0].equals("done")) break;
                fail("The conversion stopped: " + (answer.length > 1 ? answer[1] : answer[0])
                        + "\nIs this a disc of Dark Chronicle (PAL) or Dark Cloud 2 (US)?");
                return;
            }
            if (image != null) {
                getSharedPreferences(ChronicleTwoSetupActivity.PREFS, MODE_PRIVATE).edit().putString(ChronicleTwoSetupActivity.PREF_IMAGE, image.toString()).apply();
            }
            if (image != null) copy.delete(); // now: the game's start ends this process (ChronicleTwoRestart.java)
            deleteTree(scratch);
            note("done");
            log("> DONE. YOUR GAME IS READY");
            Log.i(TAG, "setup: game data ready after " + (System.currentTimeMillis() - start) / 1000 + " s");
            finish(State.DONE, "Dark Chronicle is ready", "Tap to play.");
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
            Thread worker = new Thread(() -> failure[0] = ChronicleTwoSetupActivity.nativeCopyImage(source.getFd(), copy.getAbsolutePath()));
            worker.start();
            log("> COPYING THE DISC IMAGE");
            long told = 0;
            while (worker.isAlive()) {
                worker.join(500);
                long done = ChronicleTwoSetupActivity.nativeCopied();
                if (done - told > 150_000_000) {
                    told = done;
                    log(String.format(java.util.Locale.ROOT, "COPIED %.2f OF %.2f GB", done / 1e9, size / 1e9));
                }
                show(String.format("Reading the disc image: %.1f of %.1f GB", done / 1e9, size / 1e9),
                        size > 0 ? (float) done / size : 0);
            }
            if (failure[0] != null && !failure[0].isEmpty()) throw new java.io.IOException(failure[0]);
        }
    }

    /**
     * What setup is doing and the memory left, in logs/ beside the game's own: a crash report (ChronicleTwoCrashReport.java) takes
     * the log of the moment, and without one a setup that Android ended says nothing. Once in ten seconds, and at each new step.
     */
    private void note(String step) {
        long now = System.currentTimeMillis();
        String name = step.replaceAll("[0-9(].*", "").trim();
        if (name.equals(notedStep) && now - noted < 10_000) return;
        boolean first = notedStep.isEmpty();
        notedStep = name;
        noted = now;
        android.app.ActivityManager.MemoryInfo memory = new android.app.ActivityManager.MemoryInfo();
        getSystemService(android.app.ActivityManager.class).getMemoryInfo(memory);
        File log = new File(runDir(), "logs/darkchronicle-setup.log");
        log.getParentFile().mkdirs();
        try (java.io.FileWriter out = new java.io.FileWriter(log, !first)) {
            // As the game's log writes its lines, which is what the collector takes for a log.
            String line = new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm:ss.SSS", java.util.Locale.ROOT).format(new java.util.Date(now))
                    + " INFO  [" + android.os.Process.myPid() + "] main     setup: ";
            if (first) out.write(line + "this Thor has " + (memory.totalMem >> 20) + " MB of memory\n");
            out.write(line + step + ", " + (memory.availMem >> 20) + " MB available" + (memory.lowMemory ? ", low" : "") + "\n");
        } catch (java.io.IOException e) {
            Log.w(TAG, "setup: no log", e);
        }
    }

    private static void deleteTree(File file) {
        File[] children = file.listFiles();
        if (children != null) for (File child : children) deleteTree(child);
        file.delete();
    }
}
