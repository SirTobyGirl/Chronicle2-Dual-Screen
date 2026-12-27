package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.util.Log;
import android.widget.Toast;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Collections;
import java.util.Map;
import java.util.SortedMap;
import java.util.TreeMap;
import org.json.JSONArray;
import org.json.JSONObject;
import org.json.JSONTokener;

/**
 * Keeps the APK up to date from the GitHub releases of this fork. On start it asks for the latest release; when its
 * build number (the tag, thor-build-N, N being the versionCode) is newer than the installed one, it asks the player:
 * a prompt with what the update contains (the "What's new:" section of every release since the installed one, so that
 * a player who missed some still reads what they brought), and Install, Later or Skip this
 * update. Skip remembers that build and asks again only for a newer one. Install downloads the APK, checks that it is
 * this app signed with the same key, and installs it.
 *
 * Installing closes the app (Android 13 does not let it reopen itself from the background), so it only happens before a town or dungeon has started (language select, title, load screen); if the player has already
 * started, the download waits in files/updates/ and is installed the next time the app starts. The first update
 * asks the player to allow installs from this app; after that Android lets the app update itself without asking.
 *
 * Off when the launch carries test arguments (chronicle.args) unless chronicle.update is true, or when
 * files/no-auto-update exists.
 */
final class ChronicleTwoUpdater {
    private static final String TAG = "ChronicleTwo";
    private static final String LATEST = "https://api.github.com/repos/SirTobyGirl/Chronicle2-Dual-Screen/releases/latest";
    private static final String RELEASES = "https://api.github.com/repos/SirTobyGirl/Chronicle2-Dual-Screen/releases?per_page=30";
    private static final String TAG_PREFIX = "thor-build-";
    private static final int MOST_LINES = 24; // of notes in the prompt, when a player catches up on many updates
    private static final String ACTION_STATUS = "org.themoonpeople.chronicletwo.UPDATE_STATUS";

    /** True until a town or dungeon has run this session (platform/android_updater.cpp). */
    static native boolean nativeBeforePlay();

    private final Activity activity;
    private final File dir;
    private final File root;
    private volatile boolean installing;
    private final SharedPreferences prefs;

    ChronicleTwoUpdater(Activity activity, File root) {
        this.activity = activity;
        this.root = root;
        this.dir = new File(root, "updates");
        this.prefs = activity.getSharedPreferences("updater", Activity.MODE_PRIVATE);
    }

    /** Starts the check on its own thread; never blocks the caller. */
    void start() {
        Intent intent = activity.getIntent();
        boolean testLaunch = intent.getStringExtra("chronicle.args") != null;
        if (!intent.getBooleanExtra("chronicle.update", !testLaunch)) return;
        if (new File(root, "no-auto-update").exists()) return;
        Thread thread = new Thread(this::run, "apk-updater");
        thread.setDaemon(true);
        thread.start();
    }

    private void run() {
        try {
            long installed = installedVersion();
            // A download the player chose to install in an earlier run goes in first: the game has not started yet.
            File staged = stagedApk(installed);
            if (staged != null) {
                Log.i(TAG, "updater: installing staged " + staged.getName());
                install(staged);
                return;
            }
            JSONObject release = fetchLatest();
            if (release == null) return;
            long latest = buildNumber(release.optString("tag_name"));
            Log.i(TAG, "updater: installed build " + installed + ", latest release build " + latest);
            // Test aid: am start ... --ez chronicle.show_update true shows the prompt for the newest release anyway;
            // --el chronicle.show_update_from 1369 as somebody coming from that build would see it.
            boolean show = activity.getIntent().getBooleanExtra("chronicle.show_update", false);
            if (show) installed = activity.getIntent().getLongExtra("chronicle.show_update_from", installed);
            if (latest <= installed && !show) return;
            String url = apkUrl(release);
            if (url == null) {
                Log.w(TAG, "updater: release " + latest + " carries no APK");
                return;
            }
            if (!show && prefs.getLong("skipped", -1) == latest) {
                Log.i(TAG, "updater: build " + latest + " was skipped");
                return;
            }
            String notes = notesSince(installed, latest, whatsNew(release.optString("body")));
            activity.runOnUiThread(() -> ask(latest, url, notes));
        } catch (Exception e) {
            Log.w(TAG, "updater: " + e);
        }
    }

    /** The notes of every release after the installed one, newest first; the newest one's alone if GitHub does not list them. */
    private static String notesSince(long installed, long latest, String newest) {
        try {
            Object list = fetch(RELEASES);
            if (!(list instanceof JSONArray)) return newest;
            JSONArray releases = (JSONArray) list;
            TreeMap<Long, String> notes = new TreeMap<>(Collections.reverseOrder());
            for (int i = 0; i < releases.length(); i++) {
                JSONObject release = releases.optJSONObject(i);
                if (release == null || release.optBoolean("draft") || release.optBoolean("prerelease")) continue;
                long build = buildNumber(release.optString("tag_name"));
                String body = release.optString("body");
                if (build > installed && build < latest && body.contains("What's new:")) notes.put(build, whatsNew(body));
            }
            return joinNotes(latest, newest, notes);
        } catch (Exception e) {
            Log.w(TAG, "updater: earlier notes: " + e);
            return newest;
        }
    }

    /** The newest release's notes, then those the player missed under their build numbers, whole releases up to MOST_LINES. */
    static String joinNotes(long latest, String newest, SortedMap<Long, String> missed) {
        if (missed.isEmpty()) return newest;
        StringBuilder all = new StringBuilder("Build " + latest + "\n" + newest);
        int lines = newest.split("\n").length;
        for (Map.Entry<Long, String> entry : missed.entrySet()) {
            if (entry.getValue().isEmpty()) continue;
            lines += entry.getValue().split("\n").length;
            if (lines > MOST_LINES) {
                all.append("\n\nOlder updates are listed on the project's GitHub page.");
                break;
            }
            all.append("\n\nBuild ").append(entry.getKey()).append('\n').append(entry.getValue());
        }
        return all.toString();
    }

    /** The prompt: what the update holds, and the player's choice. */
    private void ask(long build, String url, String notes) {
        if (activity.isFinishing()) return;
        String message = (notes.isEmpty() ? "" : (notes.startsWith("Build ") ? "What's new since you last updated:\n\n" : "What's new:\n") + notes + "\n\n")
                + "Installing closes the game; open it again to play. Your saves are kept.";
        AlertDialog dialog = new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("Update available: build " + build)
                .setMessage(message)
                .setPositiveButton("Install", (d, w) -> {
                    Thread thread = new Thread(() -> downloadAndInstall(build, url), "apk-updater");
                    thread.setDaemon(true);
                    thread.start();
                })
                .setNeutralButton("Later", (d, w) -> Log.i(TAG, "updater: build " + build + " later"))
                .setNegativeButton("Skip this update", (d, w) -> {
                    prefs.edit().putLong("skipped", build).apply();
                    Log.i(TAG, "updater: build " + build + " skipped");
                })
                .create();
        ChronicleTwoPrompts.updateAsked = true;
        ChronicleTwoPrompts.show(activity, dialog);
    }

    private void downloadAndInstall(long build, String url) {
        try {
            toast("Downloading update (build " + build + ")");
            File apk = download(url, build);
            if (apk == null || !matches(apk, build)) {
                toast("Update download failed: it will ask again next start");
                return;
            }
            // Only before play starts: installing mid-game would lose unsaved progress.
            for (int i = 0; i < 30; i++) {
                if (beforePlay()) {
                    install(apk);
                    return;
                }
                Thread.sleep(2000);
            }
            toast("Update ready: it installs the next time you start the game");
        } catch (Exception e) {
            Log.w(TAG, "updater: " + e);
        }
    }

    /**
     * What the prompt lists: the release's "What's new:" section (one "- " line per change, release-apk.sh writes it),
     * else its list of changes without the developer-only lines.
     */
    static String whatsNew(String body) {
        if (body == null) return "";
        String[] lines = body.replace("\r", "").split("\n");
        StringBuilder section = new StringBuilder();
        StringBuilder changes = new StringBuilder();
        boolean inSection = false;
        int count = 0;
        for (String line : lines) {
            String t = line.trim();
            if (t.equalsIgnoreCase("What's new:")) {
                inSection = true;
                continue;
            }
            if (inSection) {
                if (t.isEmpty()) {
                    if (section.length() > 0) inSection = false;
                    continue;
                }
                if (t.startsWith("- ")) section.append("\u2022 ").append(t.substring(2)).append('\n');
                continue;
            }
            if (t.startsWith("- ") && count < 10) {
                String c = t.substring(2);
                String lower = c.toLowerCase(java.util.Locale.ROOT);
                if (lower.startsWith("docs") || lower.startsWith("test") || lower.startsWith("readme")) continue;
                changes.append("\u2022 ").append(c.replaceFirst("^Android: ", "")).append('\n');
                count++;
            }
        }
        return (section.length() > 0 ? section : changes).toString().trim();
    }

    static boolean beforePlay() {
        try {
            return nativeBeforePlay();
        } catch (UnsatisfiedLinkError e) {
            return false;
        }
    }

    private long installedVersion() throws PackageManager.NameNotFoundException {
        return activity.getPackageManager().getPackageInfo(activity.getPackageName(), 0).getLongVersionCode();
    }

    private static long buildNumber(String tag) {
        if (tag == null || !tag.startsWith(TAG_PREFIX)) return -1;
        try {
            return Long.parseLong(tag.substring(TAG_PREFIX.length()));
        } catch (NumberFormatException e) {
            return -1;
        }
    }

    private static JSONObject fetchLatest() throws Exception {
        return (JSONObject) fetch(LATEST);
    }

    /** GitHub's answer, an object or an array; null when it does not give one. */
    private static Object fetch(String address) throws Exception {
        HttpURLConnection connection = (HttpURLConnection) new URL(address).openConnection();
        connection.setConnectTimeout(8000);
        connection.setReadTimeout(8000);
        connection.setRequestProperty("Accept", "application/vnd.github+json");
        connection.setRequestProperty("User-Agent", "ChronicleTwo-Updater");
        try {
            if (connection.getResponseCode() != 200) {
                Log.i(TAG, "updater: release check answered " + connection.getResponseCode());
                return null;
            }
            try (InputStream in = connection.getInputStream()) {
                return new JSONTokener(new String(in.readAllBytes(), StandardCharsets.UTF_8)).nextValue();
            }
        } finally {
            connection.disconnect();
        }
    }

    private static String apkUrl(JSONObject release) {
        JSONArray assets = release.optJSONArray("assets");
        if (assets == null) return null;
        for (int i = 0; i < assets.length(); i++) {
            JSONObject asset = assets.optJSONObject(i);
            if (asset != null && asset.optString("name").endsWith(".apk")) return asset.optString("browser_download_url");
        }
        return null;
    }

    private File download(String url, long build) throws Exception {
        dir.mkdirs();
        File apk = new File(dir, TAG_PREFIX + build + ".apk");
        if (apk.isFile() && matches(apk, build)) return apk;
        for (File old : listFiles()) old.delete();
        File part = new File(dir, apk.getName() + ".part");
        HttpURLConnection connection = (HttpURLConnection) new URL(url).openConnection();
        connection.setConnectTimeout(15000);
        connection.setReadTimeout(30000);
        connection.setRequestProperty("User-Agent", "ChronicleTwo-Updater");
        connection.setInstanceFollowRedirects(true);
        try {
            if (connection.getResponseCode() != 200) {
                Log.w(TAG, "updater: download answered " + connection.getResponseCode());
                return null;
            }
            try (InputStream in = connection.getInputStream(); OutputStream out = new FileOutputStream(part)) {
                byte[] buffer = new byte[256 * 1024];
                int n;
                while ((n = in.read(buffer)) > 0) out.write(buffer, 0, n);
            }
        } finally {
            connection.disconnect();
        }
        if (!part.renameTo(apk)) return null;
        Log.i(TAG, "updater: downloaded " + apk.getName() + " (" + apk.length() / 1024 + " KiB)");
        return apk;
    }

    private File[] listFiles() {
        File[] files = dir.listFiles();
        return files != null ? files : new File[0];
    }

    /** A staged download that is newer than what is installed and passes the checks, else null (stale ones go). */
    private File stagedApk(long installed) {
        File best = null;
        long bestBuild = installed;
        for (File file : listFiles()) {
            long build = file.getName().endsWith(".apk")
                    ? buildNumber(file.getName().substring(0, file.getName().length() - 4))
                    : -1;
            if (build > bestBuild && matches(file, build)) {
                if (best != null) best.delete();
                best = file;
                bestBuild = build;
            } else {
                file.delete();
            }
        }
        return best;
    }

    /** The APK is this package, at the expected build, signed with the installed app's key. */
    private boolean matches(File apk, long build) {
        PackageManager pm = activity.getPackageManager();
        int flags = PackageManager.GET_SIGNING_CERTIFICATES;
        PackageInfo archive = pm.getPackageArchiveInfo(apk.getAbsolutePath(), flags);
        try {
            PackageInfo self = pm.getPackageInfo(activity.getPackageName(), flags);
            if (archive == null || !activity.getPackageName().equals(archive.packageName)
                    || archive.getLongVersionCode() != build || archive.signingInfo == null || self.signingInfo == null
                    || !Arrays.equals(archive.signingInfo.getApkContentsSigners(),
                            self.signingInfo.getApkContentsSigners())) {
                Log.w(TAG, "updater: " + apk.getName() + " is not a matching build of this app; dropped");
                apk.delete();
                return false;
            }
            return true;
        } catch (PackageManager.NameNotFoundException e) {
            return false;
        }
    }

    private void install(File apk) throws Exception {
        if (installing) return;
        installing = true;
        toast("Installing update: the game closes, open it again to play");
        PackageInstaller installer = activity.getPackageManager().getPackageInstaller();
        PackageInstaller.SessionParams params =
                new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
        params.setAppPackageName(activity.getPackageName());
        params.setSize(apk.length());
        // Once this app installed itself, later updates need no tap (Android 12+).
        params.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED);
        int id = installer.createSession(params);
        try (PackageInstaller.Session session = installer.openSession(id)) {
            try (InputStream in = new FileInputStream(apk);
                 OutputStream out = session.openWrite("base.apk", 0, apk.length())) {
                byte[] buffer = new byte[256 * 1024];
                int n;
                while ((n = in.read(buffer)) > 0) out.write(buffer, 0, n);
                session.fsync(out);
            }
            activity.registerReceiver(new StatusReceiver(), new IntentFilter(ACTION_STATUS),
                    Context.RECEIVER_NOT_EXPORTED);
            Intent status = new Intent(ACTION_STATUS).setPackage(activity.getPackageName());
            PendingIntent pending = PendingIntent.getBroadcast(activity, id, status,
                    PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_MUTABLE);
            session.commit(pending.getIntentSender());
        }
    }

    /** The installer's answer: a confirmation screen to show (first update), or why it failed. */
    private final class StatusReceiver extends BroadcastReceiver {
        @Override
        public void onReceive(Context context, Intent intent) {
            int status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
            if (status == PackageInstaller.STATUS_PENDING_USER_ACTION) {
                Intent confirm = intent.getParcelableExtra(Intent.EXTRA_INTENT, Intent.class);
                if (confirm != null) {
                    confirm.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                    activity.startActivity(confirm);
                }
                return;
            }
            installing = false;
            if (status != PackageInstaller.STATUS_SUCCESS) {
                String message = intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE);
                Log.w(TAG, "updater: install failed (" + status + "): " + message);
                toast("Update not installed: it will try again next start");
            }
            try {
                context.unregisterReceiver(this);
            } catch (IllegalArgumentException ignored) {
                // already gone
            }
        }
    }

    private void toast(String text) {
        activity.runOnUiThread(() -> Toast.makeText(activity, text, Toast.LENGTH_LONG).show());
    }
}
