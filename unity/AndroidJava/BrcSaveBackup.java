package com.teamreptile.brc;

import android.app.Activity;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

/**
 * BRC Android in-game save backup/restore (pure Android framework, API 24+,
 * zero dependencies).
 *
 * <p>Called from Unity C# ({@code AndroidSaveBackup.cs}) via JNI. The helper
 * opens the system Storage Access Framework picker:
 * <ul>
 * <li><b>Back up:</b> {@code ACTION_CREATE_DOCUMENT} for a single
 * {@code brc-saves-YYYYMMDD-HHMMSS.zip} file. The zip contains the user's
 * {@code SaveData/*.br*} files plus a small manifest.</li>
 * <li><b>Restore:</b> {@code ACTION_OPEN_DOCUMENT} for that zip. Only known
 * save-file basenames are accepted; each is written through a
 * {@code .brctmp} file and atomically renamed into
 * {@code Application.persistentDataPath/SaveData/}. Existing saves are copied
 * best-effort to a sibling {@code SaveData-pre-restore-<timestamp>/} folder
 * first.</li>
 * </ul>
 *
 * <p>No storage permissions are requested: the picker grants one-shot access
 * to the chosen document/tree. The heavy copy runs on a daemon background
 * thread so the Unity main thread never blocks.
 */
public final class BrcSaveBackup {
    // State constants — MUST match AndroidSaveBackup.cs verbatim.
    public static final int STATE_IDLE = 0;
    public static final int STATE_PICKING = 1;
    public static final int STATE_WORKING = 2;
    public static final int STATE_DONE = 3;
    public static final int STATE_ERROR = 4;
    public static final int STATE_CANCELLED = 5;

    private static final Object sLock = new Object();
    private static final int COPY_BUFFER_SIZE = 262144; // 256 KB

    private static volatile int sState = STATE_IDLE;
    private static volatile int sFilesCopied = 0;
    private static volatile int sFilesTotal = 0;
    private static volatile long sBytesCopied = 0L;
    private static volatile String sCurrentFile = "";
    private static volatile String sStatusMessage = "";
    private static volatile boolean sCancelRequested = false;
    private static volatile boolean sExport = false;
    private static volatile String sSaveDir = null;
    private static volatile Context sAppContext = null;

    private BrcSaveBackup() {
    }

    // ------------------------------------------------------------------
    // JNI entry points (called from Unity C#).
    // ------------------------------------------------------------------

    public static void launchExportPicker(final Activity activity, final String saveDir) {
        launchPicker(activity, saveDir, true);
    }

    public static void launchImportPicker(final Activity activity, final String saveDir) {
        launchPicker(activity, saveDir, false);
    }

    private static void launchPicker(final Activity activity, final String saveDir,
            final boolean export) {
        if (activity == null || saveDir == null || saveDir.length() == 0) {
            synchronized (sLock) {
                sState = STATE_ERROR;
                sStatusMessage = "Invalid save backup arguments.";
            }
            return;
        }
        synchronized (sLock) {
            sSaveDir = saveDir;
            sExport = export;
            try {
                sAppContext = activity.getApplicationContext();
            } catch (Exception e) {
                sAppContext = activity;
            }
            sState = STATE_PICKING;
            sCancelRequested = false;
            sFilesCopied = 0;
            sFilesTotal = 0;
            sBytesCopied = 0L;
            sCurrentFile = "";
            sStatusMessage = export
                    ? "Waiting for backup location..."
                    : "Waiting for save backup zip...";
        }
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    Intent intent = new Intent(activity, BrcSafPickerActivity.class);
                    intent.putExtra("mode", export ? "save_export" : "save_import");
                    activity.startActivity(intent);
                } catch (Exception e) {
                    onPickerError("Could not open save picker: "
                            + (e.getMessage() != null ? e.getMessage() : e.toString()));
                }
            }
        });
    }

    public static void cancelBackup() {
        sCancelRequested = true;
        synchronized (sLock) {
            if (sState == STATE_PICKING) {
                sState = STATE_CANCELLED;
                sStatusMessage = "Save backup cancelled.";
            }
        }
    }

    /**
     * Restarts the app after a successful restore so the game reloads the new
     * SaveData before any pause/quit autosave can overwrite it. Delayed briefly
     * so the in-game UI can show "RESTORED - RESTARTING...".
     */
    public static void restartApplication() {
        try {
            new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(new Runnable() {
                @Override
                public void run() {
                    try {
                        android.os.Process.killProcess(android.os.Process.myPid());
                    } catch (Exception ignored) {
                        // Best effort; the user can still close the game manually.
                    }
                }
            }, 1200L);
        } catch (Exception ignored) {
            // Best effort.
        }
    }

    public static int getState() {
        return sState;
    }

    public static int getFilesCopied() {
        return sFilesCopied;
    }

    public static int getFilesTotal() {
        return sFilesTotal;
    }

    public static long getBytesCopied() {
        return sBytesCopied;
    }

    /** Never null — "" when idle. */
    public static String getCurrentFile() {
        String value = sCurrentFile;
        return value != null ? value : "";
    }

    /** Never null — human-readable status/error. */
    public static String getStatusMessage() {
        String value = sStatusMessage;
        return value != null ? value : "";
    }

    public static void resetState() {
        synchronized (sLock) {
            sState = STATE_IDLE;
            sFilesCopied = 0;
            sFilesTotal = 0;
            sBytesCopied = 0L;
            sCurrentFile = "";
            sStatusMessage = "";
            sCancelRequested = false;
        }
    }

    // ------------------------------------------------------------------
    // Package-private callbacks invoked by BrcSafPickerActivity.
    // ------------------------------------------------------------------

    static void onPickerCancelled() {
        synchronized (sLock) {
            if (sState == STATE_PICKING) {
                sState = STATE_CANCELLED;
                sStatusMessage = "Save backup cancelled.";
            }
        }
    }

    static void onPickerError(String message) {
        synchronized (sLock) {
            sState = STATE_ERROR;
            sStatusMessage = (message != null && message.length() > 0)
                    ? message : "Save backup failed.";
        }
    }

    static void onSaveExportPicked(Context ctx, Uri fileUri) {
        startWorker(ctx, fileUri, true);
    }

    static void onSaveImportPicked(Context ctx, Uri fileUri) {
        startWorker(ctx, fileUri, false);
    }

    private static void startWorker(Context ctx, Uri uri, final boolean export) {
        final Context appCtx;
        final String saveDir;
        synchronized (sLock) {
            if (sCancelRequested) {
                sState = STATE_CANCELLED;
                sStatusMessage = "Save backup cancelled.";
                return;
            }
            if (sState != STATE_PICKING) {
                return; // Stale callback; ignore.
            }
            if (ctx == null || uri == null) {
                sState = STATE_ERROR;
                sStatusMessage = "Invalid save backup selection.";
                return;
            }
            saveDir = sSaveDir;
            Context resolved = null;
            try {
                resolved = ctx.getApplicationContext();
            } catch (Exception ignored) {
                resolved = null;
            }
            appCtx = (resolved != null) ? resolved : ctx;
            sAppContext = appCtx;
            sExport = export;
            sState = STATE_WORKING;
            sFilesCopied = 0;
            sFilesTotal = 0;
            sBytesCopied = 0L;
            sCurrentFile = "";
            sStatusMessage = export ? "Backing up saves..." : "Restoring saves...";
        }
        if (saveDir == null || saveDir.length() == 0) {
            synchronized (sLock) {
                sState = STATE_ERROR;
                sStatusMessage = "Invalid SaveData folder.";
            }
            return;
        }
        final Uri uriFinal = uri;
        Thread worker = new Thread(new Runnable() {
            @Override
            public void run() {
                if (export) {
                    exportZip(appCtx, uriFinal, saveDir);
                } else {
                    importZip(appCtx, uriFinal, saveDir);
                }
            }
        }, "BRC-SaveBackup");
        worker.setDaemon(true);
        worker.start();
    }

    // ------------------------------------------------------------------
    // Export: SaveData/*.br* -> one zip document.
    // ------------------------------------------------------------------

    private static void exportZip(Context appCtx, Uri fileUri, String saveDir) {
        File dir = new File(saveDir);
        List<File> files = collectSaveFiles(dir);
        if (files.isEmpty()) {
            fail("No save files found in " + saveDir + ".");
            return;
        }
        synchronized (sLock) {
            sFilesTotal = files.size();
            sStatusMessage = "Backing up 0/" + files.size() + " files...";
        }

        OutputStream raw = null;
        ZipOutputStream zos = null;
        try {
            ContentResolver resolver = appCtx.getContentResolver();
            raw = resolver.openOutputStream(fileUri);
            if (raw == null) {
                fail("Could not open the selected backup file for writing.");
                return;
            }
            zos = new ZipOutputStream(new BufferedOutputStream(raw));
            writeManifest(zos, files.size());

            byte[] buffer = new byte[COPY_BUFFER_SIZE];
            int index = 0;
            for (File file : files) {
                if (sCancelRequested) {
                    cancel("Save backup cancelled.");
                    return;
                }
                index++;
                String name = file.getName();
                synchronized (sLock) {
                    sCurrentFile = name;
                    sStatusMessage = "Backing up " + index + "/" + files.size() + ": " + name;
                }
                ZipEntry entry = new ZipEntry(name);
                entry.setTime(file.lastModified());
                zos.putNextEntry(entry);
                InputStream in = null;
                try {
                    in = new FileInputStream(file);
                    int read;
                    while ((read = in.read(buffer)) >= 0) {
                        if (sCancelRequested) {
                            cancel("Save backup cancelled.");
                            return;
                        }
                        zos.write(buffer, 0, read);
                        synchronized (sLock) {
                            sBytesCopied += read;
                        }
                    }
                } finally {
                    if (in != null) {
                        try {
                            in.close();
                        } catch (Exception ignored) {
                            // Best effort.
                        }
                    }
                    try {
                        zos.closeEntry();
                    } catch (Exception ignored) {
                        // Best effort.
                    }
                }
                synchronized (sLock) {
                    sFilesCopied++;
                }
            }
            zos.finish();
            zos.flush();
            done("Backed up " + files.size() + " save file(s).");
        } catch (Exception e) {
            fail("Save backup failed: " + (e.getMessage() != null ? e.getMessage() : e.toString()));
        } finally {
            if (zos != null) {
                try {
                    zos.close();
                } catch (Exception ignored) {
                    // Best effort.
                }
            } else if (raw != null) {
                try {
                    raw.close();
                } catch (Exception ignored) {
                    // Best effort.
                }
            }
        }
    }

    private static void writeManifest(ZipOutputStream zos, int fileCount) throws IOException {
        String timestamp = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss Z", Locale.US)
                .format(new Date());
        String manifest = "Bomb Rush Cyberfunk Android save backup\n"
                + "package=com.teamreptile.brc\n"
                + "created=" + timestamp + "\n"
                + "files=" + fileCount + "\n";
        ZipEntry entry = new ZipEntry("brc-save-backup.txt");
        zos.putNextEntry(entry);
        zos.write(manifest.getBytes("UTF-8"));
        zos.closeEntry();
    }

    // ------------------------------------------------------------------
    // Import: one zip document -> SaveData/*.br* (atomic, save-file only).
    // ------------------------------------------------------------------

    private static void importZip(Context appCtx, Uri fileUri, String saveDir) {
        File dir = new File(saveDir);
        try {
            if (!dir.exists() && !dir.mkdirs()) {
                fail("Could not create the SaveData folder.");
                return;
            }

            ContentResolver resolver = appCtx.getContentResolver();
            int total = countValidZipEntries(resolver, fileUri);
            if (total <= 0) {
                fail("No valid BRC save files found in the selected zip.");
                return;
            }

            // Safety net: keep a sibling copy of the current saves before
            // overwriting anything. The game never reads this folder.
            File preRestore = new File(dir.getParentFile(),
                    "SaveData-pre-restore-" + timestampForFolder());
            int previous = copyExistingSaves(dir, preRestore);

            synchronized (sLock) {
                sFilesTotal = total;
                sStatusMessage = "Restoring 0/" + total + " files...";
            }

            InputStream raw = resolver.openInputStream(fileUri);
            if (raw == null) {
                fail("Could not open the selected save backup zip.");
                return;
            }
            ZipInputStream zis = new ZipInputStream(new BufferedInputStream(raw));
            byte[] buffer = new byte[COPY_BUFFER_SIZE];
            int restored = 0;
            try {
                ZipEntry entry;
                while ((entry = zis.getNextEntry()) != null) {
                    if (sCancelRequested) {
                        cancel("Save restore cancelled.");
                        return;
                    }
                    String name = safeEntryBaseName(entry.getName());
                    if (!isSaveFileName(name)) {
                        try {
                            zis.closeEntry();
                        } catch (Exception ignored) {
                            // Best effort.
                        }
                        continue;
                    }
                    File destFile = new File(dir, name);
                    File tmpFile = new File(destFile.getAbsolutePath() + ".brctmp");
                    synchronized (sLock) {
                        sCurrentFile = name;
                        sStatusMessage = "Restoring " + (restored + 1) + "/" + total + ": " + name;
                    }
                    OutputStream out = null;
                    boolean entryOk = false;
                    try {
                        out = new FileOutputStream(tmpFile);
                        int read;
                        while ((read = zis.read(buffer)) >= 0) {
                            if (sCancelRequested) {
                                cancel("Save restore cancelled.");
                                return;
                            }
                            out.write(buffer, 0, read);
                            synchronized (sLock) {
                                sBytesCopied += read;
                            }
                        }
                        out.flush();
                        try {
                            if (out instanceof FileOutputStream) {
                                ((FileOutputStream) out).getFD().sync();
                            }
                        } catch (Exception ignored) {
                            // Best effort; close() still flushes.
                        }
                        entryOk = true;
                    } finally {
                        if (out != null) {
                            try {
                                out.close();
                            } catch (Exception ignored) {
                                // Rename check below decides success.
                            }
                        }
                        try {
                            zis.closeEntry();
                        } catch (Exception ignored) {
                            // Best effort.
                        }
                    }
                    if (!entryOk) {
                        tmpFile.delete();
                        continue;
                    }
                    if (!installTemp(tmpFile, destFile)) {
                        fail("Could not install " + name + ".");
                        return;
                    }
                    restored++;
                    synchronized (sLock) {
                        sFilesCopied++;
                    }
                }
            } finally {
                try {
                    zis.close();
                } catch (Exception ignored) {
                    // Best effort.
                }
            }

            if (restored <= 0) {
                fail("No valid BRC save files were restored.");
                return;
            }
            String message = "Restored " + restored + " save file(s). Restart the game to load them.";
            if (previous > 0) {
                message += " Previous saves copied to " + preRestore.getName() + ".";
            }
            done(message);
        } catch (Exception e) {
            fail("Save restore failed: " + (e.getMessage() != null ? e.getMessage() : e.toString()));
        }
    }

    private static int countValidZipEntries(ContentResolver resolver, Uri fileUri) {
        InputStream raw = null;
        ZipInputStream zis = null;
        int count = 0;
        try {
            raw = resolver.openInputStream(fileUri);
            if (raw == null) {
                return 0;
            }
            zis = new ZipInputStream(new BufferedInputStream(raw));
            ZipEntry entry;
            while ((entry = zis.getNextEntry()) != null) {
                if (isSaveFileName(safeEntryBaseName(entry.getName()))) {
                    count++;
                }
                try {
                    zis.closeEntry();
                } catch (Exception ignored) {
                    // Best effort.
                }
            }
        } catch (Exception ignored) {
            // Counting is best-effort; the extraction pass reports real errors.
        } finally {
            if (zis != null) {
                try {
                    zis.close();
                } catch (Exception ignored) {
                    // Best effort.
                }
            } else if (raw != null) {
                try {
                    raw.close();
                } catch (Exception ignored) {
                    // Best effort.
                }
            }
        }
        return count;
    }

    private static List<File> collectSaveFiles(File dir) {
        List<File> files = new ArrayList<File>();
        File[] children = dir.listFiles();
        if (children == null) {
            return files;
        }
        for (File child : children) {
            if (child.isFile() && isSaveFileName(child.getName())) {
                files.add(child);
            }
        }
        return files;
    }

    /**
     * Only the game's save artifacts. Rejects temp/sidecar files so a backup
     * never captures a half-written {@code .brctmp}/{@code .tmp}.
     */
    private static boolean isSaveFileName(String name) {
        if (name == null || name.length() == 0) {
            return false;
        }
        if (name.charAt(0) == '.' || name.indexOf('/') >= 0 || name.indexOf('\\') >= 0) {
            return false;
        }
        String lower = name.toLowerCase(Locale.US);
        if (lower.endsWith(".tmp") || lower.endsWith(".bak") || lower.endsWith(".brctmp")) {
            return false;
        }
        return lower.endsWith(".brp") || lower.endsWith(".brs") || lower.endsWith(".brss")
                || lower.endsWith(".brps") || lower.endsWith(".bra");
    }

    /** Reject traversal and return only the entry's basename. */
    private static String safeEntryBaseName(String entryName) {
        if (entryName == null || entryName.length() == 0) {
            return "";
        }
        if (entryName.indexOf("..") >= 0 || entryName.indexOf('\\') >= 0
                || entryName.charAt(0) == '/') {
            return "";
        }
        while (entryName.startsWith("./")) {
            entryName = entryName.substring(2);
        }
        int slash = entryName.lastIndexOf('/');
        return (slash >= 0) ? entryName.substring(slash + 1) : entryName;
    }

    private static int copyExistingSaves(File sourceDir, File destDir) {
        List<File> files = collectSaveFiles(sourceDir);
        if (files.isEmpty()) {
            return 0;
        }
        if (!destDir.exists() && !destDir.mkdirs()) {
            return 0;
        }
        int copied = 0;
        for (File source : files) {
            File dest = new File(destDir, source.getName());
            if (copyFile(source, dest)) {
                copied++;
            }
        }
        return copied;
    }

    private static boolean copyFile(File source, File dest) {
        InputStream in = null;
        OutputStream out = null;
        try {
            in = new FileInputStream(source);
            out = new FileOutputStream(dest);
            byte[] buffer = new byte[COPY_BUFFER_SIZE];
            int read;
            while ((read = in.read(buffer)) >= 0) {
                out.write(buffer, 0, read);
            }
            out.flush();
            return true;
        } catch (Exception ignored) {
            dest.delete();
            return false;
        } finally {
            if (out != null) {
                try {
                    out.close();
                } catch (Exception ignored) {
                    // Best effort.
                }
            }
            if (in != null) {
                try {
                    in.close();
                } catch (Exception ignored) {
                    // Best effort.
                }
            }
        }
    }

    private static boolean installTemp(File tmpFile, File destFile) {
        try {
            if (destFile.exists()) {
                if (!tmpFile.renameTo(destFile)) {
                    destFile.delete();
                    if (!tmpFile.renameTo(destFile)) {
                        tmpFile.delete();
                        return false;
                    }
                }
            } else if (!tmpFile.renameTo(destFile)) {
                tmpFile.delete();
                return false;
            }
            return true;
        } catch (Exception e) {
            tmpFile.delete();
            return false;
        }
    }

    private static String timestampForFolder() {
        return new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date());
    }

    // ------------------------------------------------------------------
    // State helpers.
    // ------------------------------------------------------------------

    private static void done(String message) {
        synchronized (sLock) {
            sState = STATE_DONE;
            sCurrentFile = "";
            sStatusMessage = (message != null && message.length() > 0)
                    ? message : "Save backup complete.";
        }
    }

    private static void fail(String message) {
        synchronized (sLock) {
            sState = STATE_ERROR;
            sStatusMessage = (message != null && message.length() > 0)
                    ? message : "Save backup failed.";
        }
    }

    private static void cancel(String message) {
        synchronized (sLock) {
            sState = STATE_CANCELLED;
            sStatusMessage = (message != null && message.length() > 0)
                    ? message : "Save backup cancelled.";
        }
    }
}
