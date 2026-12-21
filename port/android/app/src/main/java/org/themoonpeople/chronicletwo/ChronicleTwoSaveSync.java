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
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Keeps the game's saves in step (everything under the save root that the PC port's docs say to back up: saves/
 * with the numbered saves and autosave.json, the album and Extras cards mc0/ and mc1/, imported/ and
 * quick_loadout.txt, in the same layout as the PC port's save root, sub-folders included) with a folder the user picks with Android's folder picker, such as one in Google Drive or a Syncthing
 * folder that the PC reads too. The game only ever touches its local copy.
 *
 * A file that changed on one side since the last sync is copied to the other. A file that changed on both takes the
 * newer one and the other is kept in save_sync_backups/. Nothing is ever deleted. The choice is kept here, not in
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
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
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

    void pick() {
        if (picking) return;
        picking = true;
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
        activity.startActivityForResult(intent, REQUEST_PICK);
    }

    /** Returns whether the result was ours. */
    boolean onResult(int request, int result, Intent data) {
        if (request != REQUEST_PICK) return false;
        picking = false;
        pickedAt = android.os.SystemClock.uptimeMillis();
        if (result == Activity.RESULT_OK && data != null && data.getData() != null) {
            Uri uri = data.getData();
            activity.getContentResolver().takePersistableUriPermission(uri,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
            prefs.edit().putString("tree", uri.toString()).apply();
            state.delete(); // a new folder is compared from scratch
            status = "Ready";
            syncAsync();
        }
        return true;
    }

    void clear() {
        if (picking || android.os.SystemClock.uptimeMillis() - pickedAt < 1500) return;
        Uri uri = tree();
        if (uri != null) {
            try {
                activity.getContentResolver().releasePersistableUriPermission(uri,
                        Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
            } catch (RuntimeException ignored) {
            }
        }
        prefs.edit().remove("tree").apply();
        state.delete();
        status = "Off";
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
        if (enabled()) worker.submit(this::syncSafely);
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

    private Map<String, long[]> loadState() {
        Map<String, long[]> map = new HashMap<>();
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
                map.put(key, new long[] {a.getLong(0), a.getLong(1), a.getLong(2), a.getLong(3)});
            }
        } catch (Exception ignored) {
            // none yet, or unreadable: every file is compared from scratch
        }
        return map;
    }

    private void saveState(Map<String, long[]> map) throws Exception {
        JSONObject root = new JSONObject();
        for (Map.Entry<String, long[]> e : map.entrySet()) {
            long[] v = e.getValue();
            root.put(e.getKey(), new JSONArray(new long[] {v[0], v[1], v[2], v[3]}));
        }
        File temp = new File(state.getPath() + ".tmp");
        try (OutputStream out = new FileOutputStream(temp)) {
            out.write(root.toString().getBytes("UTF-8"));
        }
        if (!temp.renameTo(state)) throw new java.io.IOException("cannot write " + state);
    }

    /** Whether a local save differs from what the last sync recorded and has stopped changing. */
    private boolean localDirty(long quietMs) {
        Map<String, long[]> map = loadState();
        long now = System.currentTimeMillis();
        for (String path : localPaths()) {
            File f = new File(saves, path);
            long[] s = map.get(path);
            boolean changed = s == null || s[0] != f.lastModified() || s[1] != f.length();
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
        File[] list = new File(saves, dir).listFiles();
        if (list == null) return;
        for (File f : list) {
            if (skipped(f.getName())) continue;
            if (f.isDirectory()) addLocal(paths, dir + "/" + f.getName());
            else if (f.isFile()) paths.add(dir + "/" + f.getName());
        }
    }

    private void sync(Uri tree, int[] counts) throws Exception {
        Map<String, long[]> map = loadState();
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
    private void syncDir(Uri tree, String parentId, Map<String, Remote> parent, String name, String path, Map<String, long[]> map,
            int[] counts, String stamp) throws Exception {
        Remote remoteDir = parent.get(name);
        File localDir = new File(saves, path);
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

    private void syncFile(Uri tree, String parentId, String path, File local, Remote remote, Map<String, long[]> map,
            int[] counts, String stamp) throws Exception {
        long[] s = map.get(path);
        boolean haveLocal = local.isFile();
        boolean haveRemote = remote != null && !remote.dir;
        boolean localChanged = haveLocal && (s == null || s[0] != local.lastModified() || s[1] != local.length());
        boolean remoteChanged = haveRemote && (s == null || s[2] != remote.modified || s[3] != remote.size);
        if (!haveLocal && !haveRemote) return;
        boolean push;
        if (!haveRemote) {
            push = true; // never deletes: a file missing on one side is sent from the other
        } else if (!haveLocal) {
            push = false;
        } else if (localChanged && remoteChanged) {
            push = local.lastModified() >= remote.modified; // the newer wins, the older is kept
            keepBackup(tree, path, push ? remote : null, push ? null : local, stamp);
        } else if (localChanged) {
            push = true;
        } else if (remoteChanged) {
            push = false;
        } else {
            return;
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
            long before = local.lastModified();
            try (InputStream in = new FileInputStream(local);
                    OutputStream out = activity.getContentResolver().openOutputStream(target, "wt")) {
                copy(in, out);
            }
            if (local.lastModified() != before) throw new java.io.IOException(path + " changed while it was sent");
            Remote now = stat(tree, parentId, local.getName());
            map.put(path, new long[] {local.lastModified(), local.length(), now != null ? now.modified : 0, now != null ? now.size : 0});
            counts[0]++;
        } else {
            File temp = new File(local.getPath() + ".sync");
            local.getParentFile().mkdirs();
            try (InputStream in = activity.getContentResolver().openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree, remote.id));
                    OutputStream out = new FileOutputStream(temp)) {
                copy(in, out);
            }
            if (remote.size > 0 && temp.length() != remote.size) {
                temp.delete();
                throw new java.io.IOException(path + " was cut short");
            }
            if (remote.modified > 0) temp.setLastModified(remote.modified);
            if (!temp.renameTo(local)) throw new java.io.IOException("cannot replace " + local);
            map.put(path, new long[] {local.lastModified(), local.length(), remote.modified, remote.size});
            counts[1]++;
        }
    }

    /** The side about to be overwritten, kept locally. */
    private void keepBackup(Uri tree, String path, Remote remoteLoser, File localLoser, String stamp) throws Exception {
        File out = new File(new File(backups, stamp), path);
        out.getParentFile().mkdirs();
        if (localLoser != null) {
            try (InputStream in = new FileInputStream(localLoser); OutputStream o = new FileOutputStream(out)) {
                copy(in, o);
            }
        } else if (remoteLoser != null) {
            try (InputStream in = activity.getContentResolver().openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree, remoteLoser.id));
                    OutputStream o = new FileOutputStream(out)) {
                copy(in, o);
            }
        }
    }

    private static void copy(InputStream in, OutputStream out) throws java.io.IOException {
        byte[] buffer = new byte[64 * 1024];
        int n;
        while ((n = in.read(buffer)) > 0) out.write(buffer, 0, n);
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
