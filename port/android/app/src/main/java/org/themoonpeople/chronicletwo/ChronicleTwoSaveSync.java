package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.provider.DocumentsContract;
import android.util.Log;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.TreeSet;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Keeps the cloud saves in step, with the album and Extras cards mc0/ and mc1/, imported/ and quick_loadout.txt (all in the
 * same layout as the PC port's save root, sub-folders included), with a folder the user picks with Android's folder picker, such as one in Google Drive or a Syncthing
 * folder that the PC reads too. The game only ever touches its local copy.
 *
 * The folder's saves/ is cloud/saves/ here: a save is the cloud's because the player saved it there or because it came from the
 * folder. The saves of this device, saves/ here, are never sent.
 *
 * A file that changed on one side since the last sync is copied to the other. A file that changed on both takes the
 * newer one. A copy that gets replaced is kept in save_sync_backups/, and nothing is ever deleted. The choice is kept here, not in
 * config.json or a save, because Android needs it before the game starts (docs/ANDROID_THOR.md).
 */
final class ChronicleTwoSaveSync {
    static final int REQUEST_PICK = 4711;
    private static final String TAG = "ChronicleTwo";
    // Whole folders, sub-folders included (the cards keep each entry in a folder of its own).
    private static final String[] DIRECTORIES = {"saves", "mc0", "mc1", "imported"};
    private static final String[] FILES = {"quick_loadout.txt"};
    private static final long POLL_MS = 15000;
    private static final long QUIET_MS = 5000; // a save written less than this ago may still be being written

    private final Activity activity;
    private final File saves;
    private final File state;
    private final File backups;
    private final SharedPreferences prefs;
    private static final String SAVES = "saves/";
    private static final Pattern NUMBERED = Pattern.compile("BESCES-51190dkcl(\\d+)(\\.card2)?(\\.json)?");
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final AtomicInteger jobs = new AtomicInteger(); // syncs asked for and not over
    private final Handler handler = new Handler(Looper.getMainLooper());
    private volatile String status = "Off";
    private boolean polling;

    ChronicleTwoSaveSync(Activity activity, File runDir) {
        this.activity = activity;
        this.saves = new File(runDir, "saves");
        this.state = new File(runDir, "save_sync_state.json");
        this.backups = new File(runDir, "save_sync_backups");
        this.prefs = activity.getSharedPreferences("save_sync", Activity.MODE_PRIVATE);
        status = tree() == null ? "Off" : "Ready";
        moveSyncedSaves();
    }

    /**
     * Until cloud saves were told apart, every save was synced. Those that were are cloud saves from now on, so they stay in step
     * and are not listed twice.
     */
    private void moveSyncedSaves() {
        if (tree() == null || prefs.getBoolean("cloud_saves", false)) return;
        boolean any = false;
        for (String path : loadState().keySet()) {
            if (!path.startsWith(SAVES)) continue;
            File from = new File(saves, path);
            File to = localFile(path);
            any = true;
            if (!from.isFile() || to.exists()) continue;
            to.getParentFile().mkdirs();
            if (!from.renameTo(to)) {
                Log.w(TAG, "save sync: could not move " + from);
                return; // tried again at the next start
            }
        }
        prefs.edit().putBoolean("cloud_saves", true).putBoolean("read", any).commit();
    }

    /** Where a path of the folder is kept here. */
    private File localFile(String path) {
        return new File(saves, path.equals("saves") || path.startsWith(SAVES) ? "cloud/" + path : path);
    }

    /** For the save screen: "off", "picking", "syncing", "ready", or "failed" while the chosen folder has never been read. */
    String state() {
        if (picking) return "picking";
        if (jobs.get() > 0) return "syncing";
        if (tree() == null) return "off";
        return prefs.getBoolean("read", false) ? "ready" : "failed";
    }

    String folder() {
        return tree() == null ? "" : prefs.getString("folder", "Cloud folder");
    }

    private Uri tree() {
        String uri = prefs.getString("tree", null);
        return uri == null ? null : Uri.parse(uri);
    }

    String status() {
        return status;
    }

    boolean enabled() {
        return tree() != null;
    }

    /**
     * The picker is open. The Options row's Left/Right repeats while the game has no focus (the button stays held
     * from the game's view), and every call stacked one more picker: choosing a folder then just showed the next.
     */
    private volatile boolean picking;
    /** When the picker returned: a repeat that arrives just after must not turn the new folder off again. */
    private volatile long pickedAt;

    /** From the game's thread, which reads the state right after: whether pick() is to follow. */
    synchronized boolean askToPick() {
        if (picking) return false;
        picking = true;
        return true;
    }

    /** After askToPick(). */
    void pick() {
        picking = true;
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
        try {
            activity.startActivityForResult(intent, REQUEST_PICK);
        } catch (android.content.ActivityNotFoundException e) {
            picking = false;
            Log.w(TAG, "save sync: no folder picker on this device");
        }
    }

    /** Returns whether the result was ours. */
    boolean onResult(int request, int result, Intent data) {
        if (request != REQUEST_PICK) return false;
        pickedAt = android.os.SystemClock.uptimeMillis();
        if (result == Activity.RESULT_OK && data != null && data.getData() != null) {
            Uri uri = data.getData();
            activity.getContentResolver().takePersistableUriPermission(uri,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
            submit(() -> {
                changeFolder(uri);
                syncSafely();
            });
        }
        picking = false;
        return true;
    }

    private void submit(Runnable job) {
        jobs.incrementAndGet();
        worker.submit(() -> {
            try {
                job.run();
            } catch (RuntimeException e) {
                Log.w(TAG, "save sync failed", e);
            } finally {
                jobs.decrementAndGet();
            }
        });
    }

    /** The cloud saves here are the old folder's: brought up to date there, then put away. */
    private synchronized void changeFolder(Uri uri) {
        Uri old = tree();
        if (uri.equals(old)) return;
        if (old != null) {
            syncSafely();
            releaseCloud(false);
            release(old);
        }
        state.delete(); // a new folder is compared from scratch
        prefs.edit().putString("tree", uri.toString()).putBoolean("cloud_saves", true).putBoolean("read", false)
                .putString("folder", folderName(uri)).commit();
        status = "Ready";
    }

    /**
     * Empties cloud/saves/. What the folder does not have yet, or everything with `all`, becomes a save of this device under the
     * next free number; the rest is only a copy of the folder's and goes to save_sync_backups/.
     */
    private void releaseCloud(boolean all) {
        File[] list = localFile("saves").listFiles();
        if (list == null) return;
        Map<String, Synced> map = loadState();
        String stamp = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date());
        File away = new File(new File(backups, stamp), "cloud");
        File own = new File(saves, "saves");
        own.mkdirs();
        for (File f : list) {
            if (skipped(f.getName()) || !f.isFile()) continue;
            Synced s = map.get(SAVES + f.getName());
            File to = null;
            if (all || s == null || !s.sameLocal(f)) {
                if (NUMBERED.matcher(f.getName()).matches()) to = new File(own, saveName(freeNumber(usedHere())));
                else if (!new File(own, f.getName()).exists()) to = new File(own, f.getName());
            }
            if (to == null) {
                away.mkdirs();
                to = new File(away, f.getName());
            }
            if (!f.renameTo(to)) Log.w(TAG, "save sync: could not move " + f);
        }
    }

    private static String saveName(int number) {
        return "BESCES-51190dkcl" + number + ".json";
    }

    /** The numbers this device's own saves use, the unconverted ones on the cards among them. */
    private TreeSet<String> usedHere() {
        TreeSet<String> names = new TreeSet<>();
        for (String dir : new String[] {"saves", "mc0", "mc1"}) {
            String[] list = new File(saves, dir).list();
            if (list != null) names.addAll(java.util.Arrays.asList(list));
        }
        return names;
    }

    private static int freeNumber(Iterable<String> names) {
        TreeSet<Integer> used = new TreeSet<>();
        for (String name : names) {
            Matcher m = NUMBERED.matcher(name);
            if (m.matches() && m.group(1).length() < 10) used.add(Integer.parseInt(m.group(1)));
        }
        int number = 0;
        while (used.contains(number)) number++;
        return number;
    }

    private void release(Uri uri) {
        try {
            activity.getContentResolver().releasePersistableUriPermission(uri,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        } catch (RuntimeException ignored) {
        }
    }

    void clear() {
        if (picking || android.os.SystemClock.uptimeMillis() - pickedAt < 1500) return;
        submit(() -> {
            synchronized (this) {
                Uri uri = tree();
                if (uri == null) return;
                syncSafely();
                releaseCloud(true); // still here, and no longer in step
                release(uri);
                prefs.edit().remove("tree").remove("read").remove("folder").commit();
                state.delete();
                status = "Off";
            }
        });
    }

    /** Before the game starts, so it loads the newest saves; gives up on a slow folder after the limit. */
    void syncBeforeStart(long limitSeconds) {
        if (!enabled()) return;
        Future<?> job = worker.submit(this::syncSafely);
        try {
            job.get(limitSeconds, TimeUnit.SECONDS);
        } catch (Exception e) {
            status = "Folder too slow at start; syncing in the background";
            Log.w(TAG, "save sync: still running after " + limitSeconds + " s");
        }
    }

    void syncAsync() {
        if (enabled()) submit(this::syncSafely);
    }

    /** While the game runs: a save changed here goes out once it has been quiet for a moment. */
    void startPolling() {
        if (polling) return;
        polling = true;
        handler.postDelayed(this::poll, POLL_MS);
    }

    void stopPolling() {
        polling = false;
        handler.removeCallbacksAndMessages(null);
        if (enabled()) worker.submit(() -> {
            if (localDirty(0)) syncSafely();
        });
    }

    private void poll() {
        if (!polling) return;
        if (enabled()) {
            worker.submit(() -> {
                if (localDirty(QUIET_MS)) syncSafely();
            });
        }
        handler.postDelayed(this::poll, POLL_MS);
    }

    // ---- the sync ----

    /** A file as the last sync left it on both sides. */
    private static final class Synced {
        final long localModified, localSize, remoteModified, remoteSize;
        final String hash; // of the contents; empty in a state written before the hash was added

        Synced(long localModified, long localSize, long remoteModified, long remoteSize, String hash) {
            this.localModified = localModified;
            this.localSize = localSize;
            this.remoteModified = remoteModified;
            this.remoteSize = remoteSize;
            this.hash = hash;
        }

        boolean sameLocal(File f) {
            return localModified == f.lastModified() && localSize == f.length();
        }
    }

    private static final class Remote {
        String id;
        boolean dir;
        long modified;
        long size;
    }

    private synchronized void syncSafely() {
        Uri tree = tree();
        if (tree == null) return;
        try {
            status = "Syncing...";
            int[] counts = new int[2]; // up, down
            sync(tree, counts);
            prefs.edit().putBoolean("read", true).putString("folder", folderName(tree)).apply();
            String when = new SimpleDateFormat("HH:mm", Locale.US).format(new Date());
            status = folderName(tree) + " - synced " + when + (counts[0] + counts[1] > 0 ? " (" + counts[0] + " up, " + counts[1] + " down)" : "");
            Log.i(TAG, "save sync: " + counts[0] + " up, " + counts[1] + " down");
        } catch (Exception e) {
            status = "Failed: " + e.getMessage();
            Log.w(TAG, "save sync failed", e);
        }
    }

    private String folderName(Uri tree) {
        try (Cursor c = activity.getContentResolver().query(
                DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree)),
                new String[] {DocumentsContract.Document.COLUMN_DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) return c.getString(0);
        } catch (RuntimeException ignored) {
        }
        return "Folder";
    }

    private Map<String, Synced> loadState() {
        Map<String, Synced> map = new HashMap<>();
        try (InputStream in = new FileInputStream(state)) {
            byte[] bytes = new byte[(int) state.length()];
            int n = 0;
            while (n < bytes.length) {
                int r = in.read(bytes, n, bytes.length - n);
                if (r < 0) break;
                n += r;
            }
            JSONObject root = new JSONObject(new String(bytes, 0, n, "UTF-8"));
            for (java.util.Iterator<String> it = root.keys(); it.hasNext();) {
                String key = it.next();
                JSONArray a = root.getJSONArray(key);
                map.put(key, new Synced(a.getLong(0), a.getLong(1), a.getLong(2), a.getLong(3), a.optString(4, "")));
            }
        } catch (Exception ignored) {
            // none yet, or unreadable: every file is compared from scratch
        }
        return map;
    }

    private void saveState(Map<String, Synced> map) throws Exception {
        JSONObject root = new JSONObject();
        for (Map.Entry<String, Synced> e : map.entrySet()) {
            Synced v = e.getValue();
            root.put(e.getKey(), new JSONArray().put(v.localModified).put(v.localSize).put(v.remoteModified).put(v.remoteSize).put(v.hash));
        }
        File temp = new File(state.getPath() + ".tmp");
        try (OutputStream out = new FileOutputStream(temp)) {
            out.write(root.toString().getBytes("UTF-8"));
        }
        if (!temp.renameTo(state)) throw new java.io.IOException("cannot write " + state);
    }

    /** Whether a local save differs from what the last sync recorded and has stopped changing. */
    private boolean localDirty(long quietMs) {
        Map<String, Synced> map = loadState();
        long now = System.currentTimeMillis();
        for (String path : localPaths()) {
            File f = localFile(path);
            Synced s = map.get(path);
            boolean changed = s == null || !s.sameLocal(f);
            if (changed && now - f.lastModified() >= quietMs) return true;
        }
        return false;
    }

    /** A file being written (the game's ".<n>.tmp", this class's ".sync") or a hidden one: never synced. */
    private static boolean skipped(String name) {
        return name.startsWith(".") || name.endsWith(".tmp") || name.endsWith(".sync");
    }

    private TreeSet<String> localPaths() {
        TreeSet<String> paths = new TreeSet<>();
        for (String dir : DIRECTORIES) addLocal(paths, dir);
        for (String name : FILES) if (new File(saves, name).isFile()) paths.add(name);
        return paths;
    }

    private void addLocal(TreeSet<String> paths, String dir) {
        File[] list = localFile(dir).listFiles();
        if (list == null) return;
        for (File f : list) {
            if (skipped(f.getName())) continue;
            if (f.isDirectory()) addLocal(paths, dir + "/" + f.getName());
            else if (f.isFile()) paths.add(dir + "/" + f.getName());
        }
    }

    private void sync(Uri tree, int[] counts) throws Exception {
        Map<String, Synced> map = loadState();
        String rootId = DocumentsContract.getTreeDocumentId(tree);
        Map<String, Remote> top = list(tree, rootId);
        String stamp = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date());
        try {
            for (String dir : DIRECTORIES) syncDir(tree, rootId, top, dir, dir, map, counts, stamp);
            for (String name : FILES) {
                Remote r = top.get(name);
                syncFile(tree, rootId, name, new File(saves, name), r != null && !r.dir ? r : null, map, counts, stamp);
            }
        } finally {
            saveState(map);
        }
    }

    /** One folder, both ways, then each sub-folder the same way. */
    private void syncDir(Uri tree, String parentId, Map<String, Remote> parent, String name, String path, Map<String, Synced> map,
            int[] counts, String stamp) throws Exception {
        Remote remoteDir = parent.get(name);
        File localDir = localFile(path);
        File[] local = localDir.listFiles();
        boolean haveLocal = false;
        if (local != null) for (File f : local) haveLocal = haveLocal || !skipped(f.getName());
        if (remoteDir != null && !remoteDir.dir) {
            Log.w(TAG, "save sync: " + path + " is a file in the folder, not a folder; left alone");
            return;
        }
        if (remoteDir == null) {
            if (!haveLocal) return; // nothing here and nothing there
            remoteDir = new Remote();
            remoteDir.dir = true;
            remoteDir.id = documentId(DocumentsContract.createDocument(activity.getContentResolver(),
                    DocumentsContract.buildDocumentUriUsingTree(tree, parentId), DocumentsContract.Document.MIME_TYPE_DIR, name));
        }
        Map<String, Remote> remote = list(tree, remoteDir.id);
        TreeSet<String> names = new TreeSet<>(remote.keySet());
        if (local != null) for (File f : local) names.add(f.getName());
        if (!remote.isEmpty()) localDir.mkdirs();
        for (String child : names) {
            if (skipped(child)) continue;
            Remote r = remote.get(child);
            File f = new File(localDir, child);
            if ((r != null && r.dir) || f.isDirectory()) {
                syncDir(tree, remoteDir.id, remote, child, path + "/" + child, map, counts, stamp);
            } else {
                syncFile(tree, remoteDir.id, path + "/" + child, f, r, map, counts, stamp);
            }
        }
    }

    private void syncFile(Uri tree, String parentId, String path, File local, Remote remote, Map<String, Synced> map,
            int[] counts, String stamp) throws Exception {
        Synced s = map.get(path);
        boolean haveLocal = local.isFile();
        boolean haveRemote = remote != null && !remote.dir;
        if (!haveLocal && !haveRemote) return;
        long localModified = local.lastModified();
        long localSize = local.length();
        boolean localChanged = haveLocal && (s == null || !s.sameLocal(local));
        boolean remoteChanged = haveRemote && (s == null || s.remoteModified != remote.modified || s.remoteSize != remote.size);
        if (!localChanged && !remoteChanged && haveLocal && haveRemote) {
            if (s.hash.isEmpty()) map.put(path, new Synced(s.localModified, s.localSize, s.remoteModified, s.remoteSize, hash(local)));
            return;
        }

        File temp = new File(local.getPath() + ".sync");
        try {
            String remoteHash = null;
            if (haveRemote && (remoteChanged || !haveLocal)) {
                remoteHash = fetch(tree, remote, temp, path);
                // Google Drive stamps a file again some time after it was sent, so a new date alone is not a change.
                if (s != null && remoteHash.equals(s.hash)) remoteChanged = false;
                if (haveLocal && remoteHash.equals(hash(local))) {
                    map.put(path, new Synced(localModified, localSize, remote.modified, remote.size, remoteHash));
                    return;
                }
            }
            // Two games that were each given this number, one here and one in the folder: both are kept, the one here under the
            // next number free on both sides.
            if (s == null && haveLocal && haveRemote && path.startsWith(SAVES) && NUMBERED.matcher(local.getName()).matches()) {
                TreeSet<String> used = new TreeSet<>(list(tree, parentId).keySet());
                String[] here = local.getParentFile().list();
                if (here != null) used.addAll(java.util.Arrays.asList(here));
                File moved = new File(local.getParentFile(), saveName(freeNumber(used)));
                if (!local.renameTo(moved)) throw new java.io.IOException("cannot move " + local);
                Log.i(TAG, "save sync: " + path + " is another game in the folder; the one here is now " + moved.getName());
                syncFile(tree, parentId, SAVES + moved.getName(), moved, null, map, counts, stamp);
                haveLocal = false;
                localChanged = false;
            }
            boolean push;
            if (!haveRemote) {
                push = true; // never deletes: a file missing on one side is sent from the other
            } else if (!haveLocal) {
                push = false;
            } else if (localChanged && remoteChanged) {
                push = localModified >= remote.modified; // the newer wins, the older is kept
                if (push) keepBackup(path, temp, stamp);
            } else {
                push = localChanged;
            }
            if (push) {
                Uri target;
                if (haveRemote) {
                    target = DocumentsContract.buildDocumentUriUsingTree(tree, remote.id);
                } else {
                    String mime = path.endsWith(".txt") ? "text/plain" : "application/octet-stream";
                    target = DocumentsContract.createDocument(activity.getContentResolver(),
                            DocumentsContract.buildDocumentUriUsingTree(tree, parentId), mime, local.getName());
                }
                String sent;
                try (InputStream in = new FileInputStream(local);
                        OutputStream out = activity.getContentResolver().openOutputStream(target, "wt")) {
                    sent = copy(in, out);
                }
                if (local.lastModified() != localModified || local.length() != localSize) {
                    throw new java.io.IOException(path + " changed while it was sent");
                }
                Remote now = stat(tree, parentId, local.getName());
                map.put(path, new Synced(localModified, localSize, now != null ? now.modified : 0, now != null ? now.size : 0, sent));
                counts[0]++;
            } else {
                // Always kept, even when only the folder's copy changed: a cloud folder can hand back an old version.
                if (haveLocal) keepBackup(path, local, stamp);
                if (remote.modified > 0) temp.setLastModified(remote.modified);
                if (local.isFile() != haveLocal || (haveLocal && (local.lastModified() != localModified || local.length() != localSize))) {
                    throw new java.io.IOException(path + " was saved again during the sync");
                }
                if (!temp.renameTo(local)) throw new java.io.IOException("cannot replace " + local);
                map.put(path, new Synced(local.lastModified(), local.length(), remote.modified, remote.size, remoteHash));
                counts[1]++;
            }
        } finally {
            temp.delete();
        }
    }

    /** The folder's copy into temp; returns the hash of its contents. */
    private String fetch(Uri tree, Remote remote, File temp, String path) throws Exception {
        temp.getParentFile().mkdirs();
        String hash;
        try (InputStream in = activity.getContentResolver().openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree, remote.id));
                OutputStream out = new FileOutputStream(temp)) {
            hash = copy(in, out);
        }
        if (remote.size > 0 && temp.length() != remote.size) throw new java.io.IOException(path + " was cut short");
        return hash;
    }

    /** The side about to be overwritten, kept locally. */
    private void keepBackup(String path, File loser, String stamp) throws Exception {
        File out = new File(new File(backups, stamp), path);
        out.getParentFile().mkdirs();
        try (InputStream in = new FileInputStream(loser); OutputStream o = new FileOutputStream(out)) {
            copy(in, o);
        }
    }

    private static String hash(File file) throws Exception {
        try (InputStream in = new FileInputStream(file)) {
            return copy(in, null);
        }
    }

    /** Copies in to out, when there is one, and returns the SHA-256 of what went through. */
    private static String copy(InputStream in, OutputStream out) throws Exception {
        java.security.MessageDigest digest = java.security.MessageDigest.getInstance("SHA-256");
        byte[] buffer = new byte[64 * 1024];
        int n;
        while ((n = in.read(buffer)) > 0) {
            digest.update(buffer, 0, n);
            if (out != null) out.write(buffer, 0, n);
        }
        return String.format("%064x", new java.math.BigInteger(1, digest.digest()));
    }

    private static String documentId(Uri document) {
        return DocumentsContract.getDocumentId(document);
    }

    private Map<String, Remote> list(Uri tree, String parentId) {
        Map<String, Remote> out = new HashMap<>();
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, parentId);
        String[] columns = {DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_LAST_MODIFIED,
                DocumentsContract.Document.COLUMN_SIZE};
        try (Cursor c = activity.getContentResolver().query(children, columns, null, null, null)) {
            while (c != null && c.moveToNext()) {
                Remote r = new Remote();
                r.id = c.getString(0);
                r.dir = DocumentsContract.Document.MIME_TYPE_DIR.equals(c.getString(2));
                r.modified = c.isNull(3) ? 0 : c.getLong(3);
                r.size = c.isNull(4) ? 0 : c.getLong(4);
                out.put(c.getString(1), r);
            }
        }
        return out;
    }

    private Remote stat(Uri tree, String parentId, String name) {
        return list(tree, parentId).get(name);
    }
}
