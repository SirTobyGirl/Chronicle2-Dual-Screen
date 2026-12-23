package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.app.ApplicationExitInfo;
import android.content.SharedPreferences;
import android.os.Build;
import android.util.Log;
import android.util.TypedValue;
import android.widget.ArrayAdapter;
import android.widget.CheckBox;
import android.widget.FrameLayout;
import android.widget.ListView;
import android.widget.TextView;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * Offers to send the last crash to the project's collector (server/crash-collector), before anything native loads, so
 * a game that crashes as it starts can still be reported. Nothing is sent without a yes. "See what's sent" shows the
 * very bytes that would go, a copy of each report stays in files/sent_reports/, and saves go only when ticked. "Always
 * send" is offered after a report has gone, and the message after each later one can take it back.
 *
 * A crash is known from the game's own bundle (saves/crashes, docs/CRASH_REPORTS.md) or, when the game could not write
 * one, from Android's reason for the app's exit. A build without a collector address (crashUrl in build.gradle) does
 * nothing here. The choices are preferences of the app, never in config.json or a save.
 */
final class ChronicleTwoCrashReport {
    private static final String TAG = "ChronicleTwo";
    private static final long OLDEST_MS = 14L * 24 * 60 * 60 * 1000;
    private static final long SAME_CRASH_MS = 2 * 60 * 1000; // a bundle and an exit this close are one crash
    private static final int LOG_HEAD_LINES = 200;           // the start names the GPU driver and the data version
    private static final int LOG_TAIL_BYTES = 1536 * 1024;

    private static final int KEEP_SENT = 10; // copies in sent_reports/

    /** What a report's files are, in the player's words. */
    private static String describe(String name) {
        switch (name) {
            case "meta.json": return "Your Thor's model, Android version and app build";
            case "report.txt": return "Crash details: where the game stopped";
            case "config.json": return "Game settings";
            case "darkchronicle.log": return "Game log";
            case "autosave.json": return "Autosave";
            case "save.json": return "Newest save";
            default: return name;
        }
    }

    private static boolean isSave(String name) {
        return name.equals("autosave.json") || name.equals("save.json");
    }

    private static final class Crash {
        long at;
        File bundle;               // null when the game wrote none
        ApplicationExitInfo exit;  // null when Android kept none
    }

    private final Activity activity;
    private final File runDir;
    private final Runnable next;
    private final SharedPreferences prefs;

    private ChronicleTwoCrashReport(Activity activity, File runDir, Runnable next) {
        this.activity = activity;
        this.runDir = runDir;
        this.next = next;
        this.prefs = activity.getSharedPreferences("crash_report", Activity.MODE_PRIVATE);
    }

    /** Runs next now when there is nothing to report, else once the player has answered. Call on the UI thread. */
    static void beforeStart(Activity activity, File runDir, Runnable next) {
        // Test launches don't ask, unless: am start ... --ez chronicle.crash true
        boolean testLaunch = activity.getIntent().getStringExtra("chronicle.args") != null;
        if (BuildConfig.CRASH_URL.isEmpty() || !activity.getIntent().getBooleanExtra("chronicle.crash", !testLaunch)) {
            next.run();
            return;
        }
        new ChronicleTwoCrashReport(activity, runDir, next).start();
    }

    private void start() {
        // The build that crashed is the one that ran last, not one installed since.
        int now = installedBuild();
        int crashed = prefs.getInt("build", now);
        prefs.edit().putInt("build", now).apply();
        Crash crash = null;
        try {
            crash = find();
        } catch (RuntimeException e) {
            Log.w(TAG, "crash report: could not look for one", e);
        }
        ChronicleTwoPrompts.afterCrash = crash != null; // each launch anew: the process can outlive one
        if (crash == null) {
            next.run();
            return;
        }
        // Collected first, so what the player can look at is what goes.
        Crash found = crash;
        Thread thread = new Thread(() -> {
            Map<String, byte[]> files = null;
            try {
                files = collect(found, crashed);
            } catch (Exception | OutOfMemoryError e) {
                Log.w(TAG, "crash report: could not collect it", e);
            }
            Map<String, byte[]> collected = files;
            activity.runOnUiThread(() -> {
                if (gone()) return;
                if (collected == null) {
                    next.run();
                } else if (prefs.getBoolean("always", false)) {
                    send(found, collected, prefs.getBoolean("include_saves", false), true);
                } else {
                    ask(found, collected);
                }
            });
        }, "crash-report");
        thread.setDaemon(true);
        thread.start();
    }

    /** The app ended a process of its own on purpose just now: no crash. Committed at once, for the process that starts next. */
    static void expectedExit(Activity activity) {
        activity.getSharedPreferences("crash_report", Activity.MODE_PRIVATE).edit()
                .putLong("handled", System.currentTimeMillis() + 2000).commit();
    }

    private boolean gone() {
        return activity.isFinishing() || activity.isDestroyed();
    }

    // ---- finding ----

    private Crash find() {
        long after = Math.max(prefs.getLong("handled", 0), System.currentTimeMillis() - OLDEST_MS);
        Crash crash = new Crash();
        File[] bundles = new File(runDir, "saves/crashes").listFiles();
        if (bundles != null) {
            for (File bundle : bundles) {
                long at = new File(bundle, "report.txt").lastModified(); // 0 when there is none
                if (at > after && at > crash.at) {
                    crash.at = at;
                    crash.bundle = bundle;
                }
            }
        }
        ActivityManager manager = activity.getSystemService(ActivityManager.class);
        for (ApplicationExitInfo exit : manager.getHistoricalProcessExitReasons(activity.getPackageName(), 0, 16)) {
            if (exit.getTimestamp() <= after || !isCrash(exit)) continue;
            if (crash.bundle != null && Math.abs(exit.getTimestamp() - crash.at) < SAME_CRASH_MS) {
                crash.exit = exit;
                break;
            }
            if (exit.getTimestamp() > crash.at) { // newer than the bundle: a crash the game could not write down
                crash.at = exit.getTimestamp();
                crash.bundle = null;
                crash.exit = exit;
                break; // newest first
            }
        }
        return crash.at == 0 ? null : crash;
    }

    private static boolean isCrash(ApplicationExitInfo exit) {
        // In front, or the first setup going on behind (ChronicleTwoSetupService.java).
        boolean playing = exit.getImportance() <= ActivityManager.RunningAppProcessInfo.IMPORTANCE_FOREGROUND_SERVICE;
        switch (exit.getReason()) {
            case ApplicationExitInfo.REASON_CRASH:
            case ApplicationExitInfo.REASON_CRASH_NATIVE:
            case ApplicationExitInfo.REASON_ANR:
            case ApplicationExitInfo.REASON_INITIALIZATION_FAILURE:
                return true;
            case ApplicationExitInfo.REASON_SIGNALED:
                return exit.getStatus() != 9 || playing; // killed in the background is Android making room
            case ApplicationExitInfo.REASON_LOW_MEMORY:
            case ApplicationExitInfo.REASON_EXCESSIVE_RESOURCE_USAGE:
                return playing;
            default:
                return false;
        }
    }

    private static String reasonName(int reason) {
        switch (reason) {
            case ApplicationExitInfo.REASON_CRASH: return "CRASH";
            case ApplicationExitInfo.REASON_CRASH_NATIVE: return "CRASH_NATIVE";
            case ApplicationExitInfo.REASON_ANR: return "ANR";
            case ApplicationExitInfo.REASON_INITIALIZATION_FAILURE: return "INITIALIZATION_FAILURE";
            case ApplicationExitInfo.REASON_SIGNALED: return "SIGNALED";
            case ApplicationExitInfo.REASON_LOW_MEMORY: return "LOW_MEMORY";
            case ApplicationExitInfo.REASON_EXCESSIVE_RESOURCE_USAGE: return "EXCESSIVE_RESOURCE_USAGE";
            default: return "OTHER";
        }
    }

    // ---- asking ----

    private AlertDialog.Builder dialog(String title, String message) {
        return new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(title).setMessage(message).setCancelable(false);
    }

    private void ask(Crash crash, Map<String, byte[]> files) {
        CheckBox saves = new CheckBox(activity);
        saves.setText("Include my latest saves (helps to replay the problem)");
        saves.setChecked(false);
        FrameLayout box = new FrameLayout(activity);
        int side = Math.round(20 * activity.getResources().getDisplayMetrics().density);
        box.setPadding(side, 0, side, 0);
        if (files.keySet().stream().anyMatch(ChronicleTwoCrashReport::isSave)) box.addView(saves);
        AlertDialog dialog = dialog("Dark Chronicle closed unexpectedly last time",
                "Send a crash report to help fix it?\n\n"
                        + "It has the crash details, the game's log and settings, and your Thor's model and Android version. "
                        + "It does not have your name, email, accounts, photos from your Thor, or anything from other apps.")
                .setView(box)
                .setPositiveButton("Send", (d, w) -> {
                    prefs.edit().putBoolean("include_saves", saves.isChecked()).apply();
                    send(crash, files, saves.isChecked(), false);
                })
                .setNegativeButton("Don't send", (d, w) -> {
                    handled(crash);
                    next.run();
                })
                .setNeutralButton("See what's sent", null)
                .create();
        ChronicleTwoPrompts.show(activity, dialog);
        // Set here so that looking does not close the question.
        dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(v -> look(files, saves.isChecked()));
    }

    /** The files that would go; a tap opens one. */
    private void look(Map<String, byte[]> files, boolean withSaves) {
        List<String> names = new ArrayList<>();
        List<String> lines = new ArrayList<>();
        for (Map.Entry<String, byte[]> file : files.entrySet()) {
            if (isSave(file.getKey()) && !withSaves) continue;
            names.add(file.getKey());
            lines.add(describe(file.getKey()) + "  (" + Math.max(1, file.getValue().length / 1024) + " KB)");
        }
        ChronicleTwoPrompts.show(activity, dialog("Everything in this report: " + names.size() + " files", null)
                .setAdapter(new Lines(lines.toArray(new String[0]), 14, 9, android.graphics.Typeface.DEFAULT),
                        (d, which) -> read(files, withSaves, names.get(which)))
                .setPositiveButton("Back", null)
                .setCancelable(true)
                .create());
    }

    /** One file as it would be sent, line by line: a log or a save is too long for one text view. */
    private void read(Map<String, byte[]> files, boolean withSaves, String name) {
        ListView list = new ListView(activity);
        String[] text = new String(files.get(name), StandardCharsets.UTF_8).split("\n");
        list.setDivider(null);
        list.setAdapter(new Lines(text, 11, 1, android.graphics.Typeface.MONOSPACE));
        ChronicleTwoPrompts.show(activity, dialog(describe(name), null)
                .setView(list)
                .setPositiveButton("Back", (d, w) -> look(files, withSaves))
                .setCancelable(true)
                .setOnCancelListener(d -> look(files, withSaves))
                .create());
    }

    /** Rows of text at a size and spacing of our own: the system's rows are too tall to show every file at once. */
    private final class Lines extends ArrayAdapter<String> {
        private final int size;
        private final int gap;
        private final android.graphics.Typeface face;

        Lines(String[] text, int size, int gapDp, android.graphics.Typeface face) {
            super(activity, android.R.layout.simple_list_item_1, text);
            this.size = size;
            this.gap = Math.round(gapDp * activity.getResources().getDisplayMetrics().density);
            this.face = face;
        }

        @Override
        public android.view.View getView(int position, android.view.View old, android.view.ViewGroup parent) {
            TextView line = (TextView) super.getView(position, old, parent);
            int side = Math.round(24 * activity.getResources().getDisplayMetrics().density);
            line.setTextSize(TypedValue.COMPLEX_UNIT_SP, size);
            line.setTypeface(face);
            line.setMinHeight(0);
            line.setMinimumHeight(0);
            line.setPadding(side, gap, side, gap);
            return line;
        }
    }

    private void handled(Crash crash) {
        // Both records of this crash, whichever came last.
        long last = Math.max(crash.at, crash.exit != null ? crash.exit.getTimestamp() : 0);
        prefs.edit().putLong("handled", last).apply();
        // The game's own notice of the same crash (crash_dialog.cpp) would only ask again; it clears this file itself too.
        new File(runDir, "saves/crashes/last_crash.json").delete();
    }

    private void send(Crash crash, Map<String, byte[]> files, boolean withSaves, boolean always) {
        AlertDialog wait = dialog("Sending the crash report…", "This takes a few seconds.").create();
        ChronicleTwoPrompts.show(activity, wait);
        Thread thread = new Thread(() -> {
            String code = null;
            String problem = null;
            try {
                code = upload(files, withSaves);
            } catch (Exception e) {
                Log.w(TAG, "crash report: not sent", e);
                problem = e instanceof Refused ? e.getMessage() : "The report server could not be reached.";
            }
            String sent = code;
            String failed = problem;
            activity.runOnUiThread(() -> {
                if (gone()) return;
                wait.dismiss();
                if (sent != null) {
                    handled(crash);
                    Log.i(TAG, "crash report: sent as " + sent);
                    AlertDialog.Builder done = dialog("Report sent. Thank you!", "Your report's code is " + sent
                            + ".\nMention it if you post about this crash, so it can be found.\n\nA copy of what was sent is in the app's "
                            + "folder, in sent_reports.")
                            .setPositiveButton("Play", (d, w) -> next.run());
                    if (always) {
                        done.setNeutralButton("Stop sending automatically", (d, w) -> {
                            prefs.edit().putBoolean("always", false).apply();
                            next.run();
                        });
                    } else {
                        done.setNeutralButton("Always send after a crash", (d, w) -> {
                            prefs.edit().putBoolean("always", true).apply();
                            next.run();
                        });
                    }
                    ChronicleTwoPrompts.show(activity, done.create());
                } else {
                    ChronicleTwoPrompts.show(activity, dialog("The report was not sent", failed)
                            .setPositiveButton("Try again", (d, w) -> send(crash, files, withSaves, always))
                            .setNegativeButton("Play", (d, w) -> {
                                if (!always) handled(crash); // asked once; "always" tries again next start
                                next.run();
                            })
                            .create());
                }
            });
        }, "crash-report");
        thread.setDaemon(true);
        thread.start();
    }

    // ---- sending ----

    /** The collector answered, but did not take the report. */
    private static final class Refused extends IOException {
        final int status;

        Refused(int status, String why) {
            super(why);
            this.status = status;
        }
    }

    private String upload(Map<String, byte[]> files, boolean withSaves) throws IOException, JSONException {
        byte[] body = pack(files, withSaves);
        String code;
        try {
            code = post(body);
        } catch (Refused e) {
            if (e.status != 400 || !withSaves) throw e;
            // The collector takes only whole saves, and a crash can leave a damaged one: the report still counts.
            Log.w(TAG, "crash report: refused (" + e.getMessage() + "), sending it without saves");
            body = pack(files, false);
            code = post(body);
        }
        keepCopy(body, code);
        return code;
    }

    /** What went, for the player to look at later; the oldest go first. */
    private void keepCopy(byte[] body, String code) {
        ChronicleTwoFlair.earn(runDir, ChronicleTwoFlair.BUG_HUNTER, ChronicleTwoFlair.BUG_HUNTER);
        File dir = new File(runDir, "sent_reports");
        try {
            dir.mkdirs();
            Files.write(new File(dir, code + ".zip").toPath(), body);
            File[] kept = dir.listFiles((d, name) -> name.endsWith(".zip"));
            if (kept == null) return;
            java.util.Arrays.sort(kept, java.util.Comparator.comparingLong(File::lastModified));
            for (int i = 0; i < kept.length - KEEP_SENT; i++) kept[i].delete();
        } catch (IOException e) {
            Log.w(TAG, "crash report: no copy kept", e);
        }
    }

    private static String post(byte[] body) throws IOException, JSONException {
        HttpURLConnection connection = (HttpURLConnection) new URL(BuildConfig.CRASH_URL + "/v1/crash").openConnection();
        try {
            connection.setConnectTimeout(10000);
            connection.setReadTimeout(30000);
            connection.setInstanceFollowRedirects(false);
            connection.setRequestMethod("POST");
            connection.setRequestProperty("Content-Type", "application/zip");
            connection.setRequestProperty("User-Agent", "chronicletwo-thor");
            connection.setDoOutput(true);
            connection.setFixedLengthStreamingMode(body.length);
            try (OutputStream out = connection.getOutputStream()) {
                out.write(body);
            }
            int status = connection.getResponseCode();
            if (status != 201) {
                String why = status == 429 ? "Too many reports were sent. Try again in an hour."
                        : "The report server did not accept it (error " + status + ").";
                try (InputStream error = connection.getErrorStream()) {
                    if (error != null) Log.w(TAG, "crash report: " + status + " " + text(error));
                }
                throw new Refused(status, why);
            }
            try (InputStream in = connection.getInputStream()) {
                String code = new JSONObject(text(in)).getString("code");
                if (!code.matches("[0-9A-Z]{4,12}")) throw new IOException("a strange answer");
                return code;
            }
        } finally {
            connection.disconnect();
        }
    }

    private static String text(InputStream in) throws IOException {
        byte[] bytes = new byte[2048];
        return new String(bytes, 0, in.readNBytes(bytes, 0, bytes.length), StandardCharsets.UTF_8);
    }

    // The names and size limits are the collector's (LIMITS in collector.py).
    private Map<String, byte[]> collect(Crash crash, int build) throws IOException, JSONException {
        Map<String, byte[]> files = new LinkedHashMap<>();
        files.put("meta.json", meta(crash, build).toString(2).getBytes(StandardCharsets.UTF_8));
        File log = null;
        if (crash.bundle != null) {
            addText(files, "report.txt", new File(crash.bundle, "report.txt"), 256 * 1024);
            addText(files, "config.json", new File(crash.bundle, "config.json"), 64 * 1024);
            log = new File(crash.bundle, "darkchronicle.log");
        }
        if (log == null || !log.isFile()) log = sessionLog(crash.at);
        if (log != null) {
            byte[] trimmed = trimLog(log);
            if (trimmed.length > 0) files.put("darkchronicle.log", trimmed);
        }
        File saves = new File(runDir, "saves/saves");
        addSave(files, "autosave.json", new File(saves, "autosave.json"));
        addSave(files, "save.json", newestSlot(saves));
        return files;
    }

    private static byte[] pack(Map<String, byte[]> files, boolean withSaves) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(bytes)) {
            for (Map.Entry<String, byte[]> file : files.entrySet()) {
                if (isSave(file.getKey()) && !withSaves) continue;
                zip.putNextEntry(new ZipEntry(file.getKey()));
                zip.write(file.getValue());
                zip.closeEntry();
            }
        }
        return bytes.toByteArray();
    }

    private static JSONObject meta(Crash crash, int build) throws JSONException {
        JSONObject meta = new JSONObject();
        meta.put("app", "chronicletwo-thor");
        meta.put("build", build);
        boolean named = Build.MODEL.toLowerCase(java.util.Locale.ROOT).startsWith(Build.MANUFACTURER.toLowerCase(java.util.Locale.ROOT));
        meta.put("device", cut(named ? Build.MODEL : Build.MANUFACTURER + " " + Build.MODEL, 80));
        meta.put("android", cut(Build.VERSION.RELEASE, 40));
        if (crash.bundle != null) meta.put("session", cut(crash.bundle.getName(), 40));
        if (crash.exit != null) {
            meta.put("exit_reason", reasonName(crash.exit.getReason()));
            meta.put("exit_status", crash.exit.getStatus());
            meta.put("exit_time", crash.exit.getTimestamp());
            meta.put("exit_rss_kb", Math.max(0, crash.exit.getRss()));
            if (crash.exit.getDescription() != null) meta.put("exit_description", cut(crash.exit.getDescription(), 300));
        }
        return meta;
    }

    private static String cut(String text, int longest) {
        String clean = text.replaceAll("\\p{Cntrl}", " ");
        return clean.length() <= longest ? clean : clean.substring(0, longest);
    }

    private void addText(Map<String, byte[]> files, String name, File file, int longest) throws IOException {
        if (!file.isFile() || file.length() > longest) return;
        files.put(name, redact(new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8)).getBytes(StandardCharsets.UTF_8));
    }

    /** As it is on disk: its checksum covers every byte that matters. */
    private static void addSave(Map<String, byte[]> files, String name, File file) throws IOException {
        if (file != null && file.isFile() && file.length() <= 2 * 1024 * 1024) files.put(name, Files.readAllBytes(file.toPath()));
    }

    /** Folders of the device become names: a memory card's id, or a folder the player made, is not ours to send. */
    private String redact(String text) {
        return text.replace(runDir.getAbsolutePath(), "<files>")
                .replaceAll("(?:/storage/|/sdcard|/mnt/|content://)[^\\s\"',;)]*", "<path>");
    }

    /** The log of the session that ended at a time, for a crash the game wrote no bundle for. */
    private File sessionLog(long at) {
        File best = null;
        File[] logs = new File(runDir, "logs").listFiles((dir, name) -> name.startsWith("darkchronicle-") && name.endsWith(".log"));
        if (logs != null) {
            for (File log : logs) {
                if (Math.abs(log.lastModified() - at) < SAME_CRASH_MS && (best == null || log.lastModified() > best.lastModified())) best = log;
            }
        }
        return best;
    }

    /** The first lines and the last ones, without the renderer's timings, which are most of a long session's log. */
    private byte[] trimLog(File log) throws IOException {
        StringBuilder head = new StringBuilder();
        ArrayDeque<String> tail = new ArrayDeque<>();
        int size = 0;
        int lines = 0;
        boolean skipped = false;
        try (java.io.BufferedReader reader = new java.io.BufferedReader(
                new java.io.InputStreamReader(new java.io.FileInputStream(log), StandardCharsets.UTF_8))) { // bad bytes become U+FFFD
            for (String line; (line = reader.readLine()) != null;) {
                if (line.contains(" gfx: timing ")) continue;
                line = redact(line.length() > 4000 ? line.substring(0, 4000) : line).replace('\0', ' ');
                if (lines++ < LOG_HEAD_LINES) {
                    head.append(line).append('\n');
                    continue;
                }
                tail.add(line);
                size += line.length() + 1;
                while (size > LOG_TAIL_BYTES) {
                    size -= tail.remove().length() + 1;
                    skipped = true;
                }
            }
        }
        if (skipped) head.append("... (cut)\n");
        for (String line : tail) head.append(line).append('\n');
        return head.toString().getBytes(StandardCharsets.UTF_8);
    }

    /** The slot saved last by the game's own count: file dates change when saves are synced. */
    private static File newestSlot(File saves) {
        File[] slots = saves.listFiles((dir, name) -> name.endsWith(".json") && !name.equals("autosave.json"));
        File best = null;
        int newest = -1;
        if (slots == null) return null;
        for (File slot : slots) {
            if (slot.length() > 2 * 1024 * 1024) continue;
            try {
                int count = new JSONObject(new String(Files.readAllBytes(slot.toPath()), StandardCharsets.UTF_8))
                        .getJSONObject("header").getInt("unique_counter");
                if (count > newest) {
                    newest = count;
                    best = slot;
                }
            } catch (IOException | JSONException e) {
                Log.w(TAG, "crash report: cannot read " + slot.getName());
            }
        }
        return best;
    }

    private int installedBuild() {
        try {
            return (int) activity.getPackageManager().getPackageInfo(activity.getPackageName(), 0).getLongVersionCode();
        } catch (android.content.pm.PackageManager.NameNotFoundException e) {
            return 1; // cannot happen: it is this app
        }
    }
}
