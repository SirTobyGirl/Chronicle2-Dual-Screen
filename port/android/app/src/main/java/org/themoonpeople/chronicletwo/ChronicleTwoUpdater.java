package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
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
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Keeps the APK up to date from the GitHub releases of this fork. On start it asks for the latest release; when its
 * build number (the tag, thor-build-N, N being the versionCode) is newer than the installed one it downloads the APK
 * in the background, checks that it is this app signed with the same key, and installs it.
 *
 * Installing restarts the app, so it only happens while the game is on the title screen; if the player has already
 * started, the download waits in files/updates/ and is installed the next time the app starts. The first update
 * asks the player to allow installs from this app; after that Android lets the app update itself without asking.
 *
 * Off when the launch carries test arguments (chronicle.args) unless chronicle.update is true, or when
 * files/no-auto-update exists.
 */
final class ChronicleTwoUpdater {
    private static final String TAG = "ChronicleTwo";
    private static final String LATEST = "https://api.github.com/repos/SirTobyGirl/Chronicle2-Dual-Screen/releases/latest";
    private static final String TAG_PREFIX = "thor-build-";
    private static final String ACTION_STATUS = "org.themoonpeople.chronicletwo.UPDATE_STATUS";

    /** True while the game is on the title screen (platform/android_updater.cpp). */
    static native boolean nativeAtTitle();

    private final Activity activity;
    private final File dir;
    private final File root;
    private volatile boolean installing;

    ChronicleTwoUpdater(Activity activity, File root) {
        this.activity = activity;
        this.root = root;
        this.dir = new File(root, "updates");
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
            // A download staged by an earlier run goes in first: the game has not started yet.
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
            if (latest <= installed) return;
            String url = apkUrl(release);
            if (url == null) {
                Log.w(TAG, "updater: release " + latest + " carries no APK");
                return;
            }
            toast("Downloading update (build " + latest + ")");
            File apk = download(url, latest);
            if (apk == null || !matches(apk, latest)) return;
            // Wait for the title screen: installing mid-game would lose unsaved progress.
            for (int i = 0; i < 30; i++) {
                if (atTitle()) {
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

    private static boolean atTitle() {
        try {
            return nativeAtTitle();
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
        HttpURLConnection connection = (HttpURLConnection) new URL(LATEST).openConnection();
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
                return new JSONObject(new String(in.readAllBytes(), StandardCharsets.UTF_8));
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
        toast("Installing update: the game restarts");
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
            // The new version reopens the game when it sees this (ChronicleTwoUpdatedReceiver).
            new File(dir, ".relaunch").createNewFile();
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
