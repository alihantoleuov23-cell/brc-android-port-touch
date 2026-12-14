package red.cyberhead.brc;

import android.app.Activity;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * BRC Android SAF importer (pure Android framework, API 24+, zero dependencies).
 *
 * <p>Called from Unity C# ({@code AndroidSafImporter.cs}) via JNI. All static methods
 * are thread-safe; mutable state uses {@code volatile} fields guarded by {@code sLock}
 * for compound updates. The heavy copy work runs on a daemon background thread
 * ({@code BRC-SafImport}) so the Unity main thread is never blocked.
 *
 * <p>Uses ONLY framework classes — no support-library, no tree-document
 * helper, no external Gradle dependencies
 * (the host builds Gradle 100% offline, {@code minSdkVersion = 24}).
 */
public final class BrcSafImporter {
    // State constants — MUST match AndroidSafImporter.cs verbatim.
    public static final int STATE_IDLE = 0;
    public static final int STATE_PICKING = 1;
    public static final int STATE_IMPORTING = 2;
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
    private static volatile String sDestRootDir = null;
    private static volatile Context sAppContext = null;

    private BrcSafImporter() {
    }

    // ------------------------------------------------------------------
    // JNI entry points (called from Unity C#).
    // ------------------------------------------------------------------

    /**
     * Validate args, store destRootDir + appContext, set PICKING, clear cancel,
     * and launch {@link BrcSafPickerActivity} with mode "folder".
     */
    public static void launchFolderPicker(final Activity activity, final String destRootDir) {
        if (activity == null || destRootDir == null || destRootDir.length() == 0) {
            synchronized (sLock) {
                sState = STATE_ERROR;
                sStatusMessage = "Invalid folder picker arguments.";
            }
            return;
        }
        synchronized (sLock) {
            sDestRootDir = destRootDir;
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
            sStatusMessage = "Waiting for folder selection...";
        }
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    Intent intent = new Intent(activity, BrcSafPickerActivity.class);
                    intent.putExtra("mode", "folder");
                    activity.startActivity(intent);
                } catch (Exception e) {
                    onPickerError("Could not open folder picker: "
                            + (e.getMessage() != null ? e.getMessage() : e.toString()));
                }
            }
        });
    }

    /**
     * Validate args, store destRootDir + appContext, set PICKING, clear cancel,
     * and launch {@link BrcSafPickerActivity} with mode "zip".
     */
    public static void launchZipPicker(final Activity activity, final String destRootDir) {
        if (activity == null || destRootDir == null || destRootDir.length() == 0) {
            synchronized (sLock) {
                sState = STATE_ERROR;
                sStatusMessage = "Invalid zip picker arguments.";
            }
            return;
        }
        synchronized (sLock) {
            sDestRootDir = destRootDir;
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
            sStatusMessage = "Waiting for zip selection...";
        }
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    Intent intent = new Intent(activity, BrcSafPickerActivity.class);
                    intent.putExtra("mode", "zip");
                    activity.startActivity(intent);
                } catch (Exception e) {
                    onPickerError("Could not open zip picker: "
                            + (e.getMessage() != null ? e.getMessage() : e.toString()));
                }
            }
        });
    }

    /** Request cancellation. The importer thread observes the flag and aborts. */
    public static void cancelImport() {
        sCancelRequested = true;
        synchronized (sLock) {
            // Picker still open and no import thread yet: transition now.
            // During IMPORTING the worker thread owns the transition to
            // CANCELLED so it cannot be overwritten by a racing DONE.
            if (sState == STATE_PICKING) {
                sState = STATE_CANCELLED;
                sStatusMessage = "Import cancelled.";
            }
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
    // Package-private callbacks invoked by BrcSafPickerActivity.onActivityResult.
    // ------------------------------------------------------------------

    static void onPickerCancelled() {
        synchronized (sLock) {
            if (sState == STATE_PICKING) {
                sState = STATE_CANCELLED;
                sStatusMessage = "Import cancelled.";
            }
        }
    }

    static void onPickerError(String message) {
        synchronized (sLock) {
            sState = STATE_ERROR;
            sStatusMessage = (message != null && message.length() > 0)
                    ? message : "Import failed.";
        }
    }

    static void onFolderPicked(Context ctx, Uri treeUri) {
        final Context appCtx;
        final String destRoot;
        synchronized (sLock) {
            if (sCancelRequested) {
                sState = STATE_CANCELLED;
                sStatusMessage = "Import cancelled.";
                return;
            }
            if (sState != STATE_PICKING) {
                return; // Stale callback; ignore.
            }
            if (ctx == null || treeUri == null) {
                sState = STATE_ERROR;
                sStatusMessage = "Invalid folder selection.";
                return;
            }
            destRoot = sDestRootDir;
            Context resolved = null;
            try {
                resolved = ctx.getApplicationContext();
            } catch (Exception ignored) {
                resolved = null;
            }
            appCtx = (resolved != null) ? resolved : ctx;
            sAppContext = appCtx;
            sState = STATE_IMPORTING;
            sFilesCopied = 0;
            sFilesTotal = 0;
            sBytesCopied = 0L;
            sCurrentFile = "";
            sStatusMessage = "Scanning selected folder...";
        }
        if (destRoot == null || destRoot.length() == 0) {
            synchronized (sLock) {
                sState = STATE_ERROR;
                sStatusMessage = "Invalid destination folder.";
            }
            return;
        }
        final Uri treeUriFinal = treeUri;
        Thread worker = new Thread(new Runnable() {
            @Override
            public void run() {
                importFolder(appCtx, treeUriFinal, destRoot);
            }
        }, "BRC-SafImport");
        worker.setDaemon(true);
        worker.start();
    }

    static void onZipPicked(Context ctx, Uri fileUri) {
        final Context appCtx;
        final String destRoot;
        synchronized (sLock) {
            if (sCancelRequested) {
                sState = STATE_CANCELLED;
                sStatusMessage = "Import cancelled.";
                return;
            }
            if (sState != STATE_PICKING) {
                return; // Stale callback; ignore.
            }
            if (ctx == null || fileUri == null) {
                sState = STATE_ERROR;
                sStatusMessage = "Invalid zip selection.";
                return;
            }
            destRoot = sDestRootDir;
            Context resolved = null;
            try {
                resolved = ctx.getApplicationContext();
            } catch (Exception ignored) {
                resolved = null;
            }
            appCtx = (resolved != null) ? resolved : ctx;
            sAppContext = appCtx;
            sState = STATE_IMPORTING;
            sFilesCopied = 0;
            sFilesTotal = 0;
            sBytesCopied = 0L;
            sCurrentFile = "";
            sStatusMessage = "Opening ZIP archive...";
        }
        if (destRoot == null || destRoot.length() == 0) {
            synchronized (sLock) {
                sState = STATE_ERROR;
                sStatusMessage = "Invalid destination folder.";
            }
            return;
        }
        final Uri fileUriFinal = fileUri;
        Thread worker = new Thread(new Runnable() {
            @Override
            public void run() {
                importZip(appCtx, fileUriFinal, destRoot);
            }
        }, "BRC-SafImport");
        worker.setDaemon(true);
        worker.start();
    }

    // ------------------------------------------------------------------
    // Folder import (Storage Access Framework tree).
    // ------------------------------------------------------------------

    private static final class DocInfo {
        final String docId;
        final String displayName;
        final boolean isDir;
        final long size;

        DocInfo(String docId, String displayName, boolean isDir, long size) {
            this.docId = docId;
            this.displayName = displayName;
            this.isDir = isDir;
            this.size = size;
        }
    }

    private static final class PendingFile {
        final String docId;
        final String displayName;
        final long size;
        final String destRelative; // e.g. "Assets/core" or "Languages/English.fods"

        PendingFile(String docId, String displayName, long size, String destRelative) {
            this.docId = docId;
            this.displayName = displayName;
            this.size = size;
            this.destRelative = destRelative;
        }
    }

    private static void importFolder(Context appCtx, Uri treeUri, String destRoot) {
        try {
            File destRootDir = new File(destRoot);
            File destAssets = new File(destRootDir, "Assets");
            File destLanguages = new File(destRootDir, "Languages");
            destAssets.mkdirs();
            destLanguages.mkdirs();

            ContentResolver resolver = appCtx.getContentResolver();
            String treeDocId;
            try {
                treeDocId = DocumentsContract.getTreeDocumentId(treeUri);
            } catch (Exception e) {
                fail("Could not read the selected folder: "
                        + (e.getMessage() != null ? e.getMessage() : e.toString()));
                return;
            }

            List<DocInfo> topLevel = queryChildren(resolver, treeUri, treeDocId);
            String assetsDirDocId = null;
            String languagesDirDocId = null;
            for (DocInfo info : topLevel) {
                if (!info.isDir) {
                    continue;
                }
                if ("Assets".equals(info.displayName)) {
                    assetsDirDocId = info.docId;
                } else if ("Languages".equals(info.displayName)) {
                    languagesDirDocId = info.docId;
                }
            }

            List<PendingFile> pending = new ArrayList<PendingFile>();

            if (assetsDirDocId != null) {
                List<DocInfo> assetsChildren = queryChildren(resolver, treeUri, assetsDirDocId);
                for (DocInfo info : assetsChildren) {
                    if (info.isDir) {
                        continue;
                    }
                    String route = routeFileName(info.displayName);
                    if (route == null) {
                        continue;
                    }
                    pending.add(new PendingFile(info.docId, info.displayName, info.size, route));
                }
            } else {
                // No Assets/ subdirectory: the picked folder may BE the Assets/
                // folder (bundle files + optional brc_asset_version.json at top).
                for (DocInfo info : topLevel) {
                    if (info.isDir) {
                        continue;
                    }
                    String route = routeFileName(info.displayName);
                    if (route == null) {
                        continue;
                    }
                    if (route.startsWith("Languages/")) {
                        // .fods at top level without a Languages/ dir: handled
                        // in the Languages pass below to avoid double-adding.
                        continue;
                    }
                    pending.add(new PendingFile(info.docId, info.displayName, info.size, route));
                }
            }

            if (languagesDirDocId != null) {
                List<DocInfo> langChildren = queryChildren(resolver, treeUri, languagesDirDocId);
                for (DocInfo info : langChildren) {
                    if (info.isDir) {
                        continue;
                    }
                    if (isIgnorableFileName(info.displayName)) {
                        continue;
                    }
                    if (!info.displayName.toLowerCase().endsWith(".fods")) {
                        continue;
                    }
                    pending.add(new PendingFile(info.docId, info.displayName, info.size,
                            "Languages/" + info.displayName));
                }
            } else {
                // No Languages/ subdirectory: the picked folder may BE the
                // Languages/ folder (*.fods at top).
                for (DocInfo info : topLevel) {
                    if (info.isDir) {
                        continue;
                    }
                    if (isIgnorableFileName(info.displayName)) {
                        continue;
                    }
                    if (!info.displayName.toLowerCase().endsWith(".fods")) {
                        continue;
                    }
                    pending.add(new PendingFile(info.docId, info.displayName, info.size,
                            "Languages/" + info.displayName));
                }
            }

            if (pending.isEmpty()) {
                fail("No valid BRC asset files found in the selected folder. "
                        + "Please select brc-android-data/ or its Assets/ folder.");
                return;
            }

            synchronized (sLock) {
                sFilesTotal = pending.size();
                sStatusMessage = "Importing 0/" + pending.size() + " files...";
            }

            int index = 0;
            for (PendingFile item : pending) {
                index++;
                if (sCancelRequested) {
                    cancel("Import cancelled.");
                    return;
                }
                File destFile = new File(destRootDir, item.destRelative);
                synchronized (sLock) {
                    sCurrentFile = item.displayName;
                    sStatusMessage = "Importing " + index + "/" + pending.size()
                            + ": " + item.displayName;
                }
                // Fast resume: skip files that already exist with identical
                // non-zero byte size; still count toward filesCopied.
                if (item.size > 0 && destFile.exists()
                        && destFile.isFile() && destFile.length() == item.size) {
                    synchronized (sLock) {
                        sFilesCopied++;
                        sBytesCopied += destFile.length();
                    }
                    continue;
                }
                Uri docUri;
                try {
                    docUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, item.docId);
                } catch (Exception e) {
                    fail("Could not open " + item.displayName + ": "
                            + (e.getMessage() != null ? e.getMessage() : e.toString()));
                    return;
                }
                if (!copyResolverFileToDest(resolver, docUri, destFile, item.displayName)) {
                    return; // copy helper already set CANCELLED/ERROR.
                }
            }

            int assetsCount = 0;
            int langCount = 0;
            for (PendingFile item : pending) {
                if (item.destRelative.startsWith("Languages/")) {
                    langCount++;
                } else {
                    assetsCount++;
                }
            }
            synchronized (sLock) {
                sState = STATE_DONE;
                sCurrentFile = "";
                sStatusMessage = "Imported " + assetsCount + " asset file(s) and "
                        + langCount + " language file(s).";
            }
        } catch (Exception e) {
            fail("Import failed: " + (e.getMessage() != null ? e.getMessage() : e.toString()));
        }
    }

    private static List<DocInfo> queryChildren(ContentResolver resolver, Uri treeUri, String parentDocId) {
        List<DocInfo> out = new ArrayList<DocInfo>();
        Uri childrenUri;
        try {
            childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, parentDocId);
        } catch (Exception e) {
            return out;
        }
        String[] projection = new String[] {
                DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE,
                DocumentsContract.Document.COLUMN_SIZE
        };
        Cursor cursor = null;
        try {
            cursor = resolver.query(childrenUri, projection, null, null, null);
        } catch (Exception e) {
            if (cursor != null) {
                try {
                    cursor.close();
                } catch (Exception ignored) {
                    // Never crash on provider quirks.
                }
                cursor = null;
            }
            return out;
        }
        if (cursor == null) {
            return out;
        }
        try {
            int idCol = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_DOCUMENT_ID);
            int nameCol = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_DISPLAY_NAME);
            int mimeCol = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_MIME_TYPE);
            int sizeCol = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_SIZE);
            while (cursor.moveToNext()) {
                String docId = (idCol >= 0) ? cursor.getString(idCol) : null;
                String name = (nameCol >= 0) ? cursor.getString(nameCol) : null;
                String mime = (mimeCol >= 0) ? cursor.getString(mimeCol) : null;
                long size = -1L;
                if (sizeCol >= 0) {
                    try {
                        size = cursor.getLong(sizeCol);
                    } catch (Exception ignored) {
                        size = -1L;
                    }
                }
                if (docId == null || name == null) {
                    continue;
                }
                boolean isDir = DocumentsContract.Document.MIME_TYPE_DIR.equals(mime);
                out.add(new DocInfo(docId, name, isDir, size));
            }
        } finally {
            try {
                cursor.close();
            } catch (Exception ignored) {
                // Never crash on provider quirks.
            }
        }
        return out;
    }

    /**
     * Route a top-level file name to its destination relative path, or null to skip.
     * {@code *.fods} always routes to {@code Languages/}; everything else
     * importable routes to {@code Assets/}.
     */
    private static String routeFileName(String displayName) {
        if (isIgnorableFileName(displayName)) {
            return null;
        }
        if (displayName.toLowerCase().endsWith(".fods")) {
            return "Languages/" + displayName;
        }
        return "Assets/" + displayName;
    }

    /**
     * Ignore sidecars, temp files, dot-files and per-platform catalog files.
     * Allows {@code brc_asset_version.json} and extensionless AssetBundles.
     */
    private static boolean isIgnorableFileName(String displayName) {
        if (displayName == null || displayName.length() == 0) {
            return true;
        }
        if (displayName.charAt(0) == '.') {
            return true;
        }
        String lower = displayName.toLowerCase();
        if (lower.endsWith(".manifest") || lower.endsWith(".meta")
                || lower.endsWith(".tmp") || lower.endsWith(".brctmp")) {
            return true;
        }
        if ("AndroidAssetBundles".equals(displayName)
                || "StandaloneWindows64".equals(displayName)) {
            return true;
        }
        return false;
    }

    /**
     * Stream a SAF document to {@code destFile} via {@code <dest>.brctmp} +
     * atomic rename. Returns false when the import was cancelled or failed
     * (state already set); true on success.
     */
    private static boolean copyResolverFileToDest(ContentResolver resolver, Uri docUri,
            File destFile, String displayName) {
        File tmpFile = new File(destFile.getAbsolutePath() + ".brctmp");
        InputStream in = null;
        OutputStream out = null;
        try {
            try {
                in = resolver.openInputStream(docUri);
            } catch (Exception e) {
                fail("Could not open " + displayName + ": "
                        + (e.getMessage() != null ? e.getMessage() : e.toString()));
                return false;
            }
            if (in == null) {
                fail("Could not open " + displayName + ".");
                return false;
            }
            File parent = destFile.getParentFile();
            if (parent != null) {
                parent.mkdirs();
            }
            try {
                out = new FileOutputStream(tmpFile);
            } catch (Exception e) {
                fail("Could not write " + displayName + ": "
                        + (e.getMessage() != null ? e.getMessage() : e.toString()));
                return false;
            }
            byte[] buffer = new byte[COPY_BUFFER_SIZE];
            int read;
            try {
                while ((read = in.read(buffer)) >= 0) {
                    if (sCancelRequested) {
                        cancel("Import cancelled.");
                        return false;
                    }
                    out.write(buffer, 0, read);
                    synchronized (sLock) {
                        sBytesCopied += read;
                    }
                }
                out.flush();
            } catch (IOException e) {
                if (sCancelRequested) {
                    cancel("Import cancelled.");
                    return false;
                }
                fail("Could not write " + displayName + ": " + e.getMessage());
                return false;
            }
        } finally {
            if (out != null) {
                try {
                    out.close();
                } catch (Exception ignored) {
                    // Best effort; rename check below decides success.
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
        // Atomic publish: rename tmp -> dest (delete dest first if the
        // FAT/FUSE rename refuses to overwrite). Clean up .brctmp on failure.
        try {
            if (destFile.exists()) {
                if (!tmpFile.renameTo(destFile)) {
                    destFile.delete();
                    if (!tmpFile.renameTo(destFile)) {
                        tmpFile.delete();
                        fail("Could not install " + displayName + ".");
                        return false;
                    }
                }
            } else {
                if (!tmpFile.renameTo(destFile)) {
                    tmpFile.delete();
                    fail("Could not install " + displayName + ".");
                    return false;
                }
            }
        } catch (Exception e) {
            tmpFile.delete();
            fail("Could not install " + displayName + ": "
                    + (e.getMessage() != null ? e.getMessage() : e.toString()));
            return false;
        }
        synchronized (sLock) {
            sFilesCopied++;
        }
        return true;
    }

    // ------------------------------------------------------------------
    // ZIP import (ACTION_OPEN_DOCUMENT for *.zip).
    // ------------------------------------------------------------------

    private static void importZip(Context appCtx, Uri fileUri, String destRoot) {
        ContentResolver resolver = appCtx.getContentResolver();
        try {
            File destRootDir = new File(destRoot);
            File destAssets = new File(destRootDir, "Assets");
            File destLanguages = new File(destRootDir, "Languages");
            destAssets.mkdirs();
            destLanguages.mkdirs();

            String destRootCanonical;
            try {
                destRootCanonical = destRootDir.getCanonicalPath();
            } catch (Exception e) {
                fail("Invalid destination folder.");
                return;
            }

            // Fast O(central-directory) count via seekable file descriptor (~2 ms
            // on a 1.5 GB ZIP) instead of streaming all 1.5 GB twice over SAF.
            // Falls back to single-pass streaming (validTotal == 0) on non-seekable
            // providers so extraction starts immediately with live file/MB progress.
            synchronized (sLock) {
                sStatusMessage = "Reading ZIP contents...";
            }
            int validTotal = countZipEntriesFast(resolver, fileUri);
            if (sCancelRequested) {
                cancel("Import cancelled.");
                return;
            }
            if (validTotal == 0) {
                // Central directory was readable and contained zero valid BRC entries.
                fail("No valid BRC asset files found in the selected zip. "
                        + "Expected Assets/ bundles and Languages/*.fods.");
                return;
            }
            synchronized (sLock) {
                sFilesTotal = (validTotal > 0) ? validTotal : 0;
                sStatusMessage = (validTotal > 0)
                        ? ("Extracting 0/" + validTotal + " files...")
                        : "Extracting ZIP...";
            }

            InputStream raw = null;
            try {
                raw = resolver.openInputStream(fileUri);
            } catch (Exception e) {
                fail("Could not open zip: "
                        + (e.getMessage() != null ? e.getMessage() : e.toString()));
                return;
            }
            if (raw == null) {
                fail("Could not open zip.");
                return;
            }
            ZipInputStream zis = new ZipInputStream(raw);
            byte[] buffer = new byte[COPY_BUFFER_SIZE];
            int assetsCount = 0;
            int langCount = 0;
            int index = 0;
            try {
                ZipEntry entry;
                while ((entry = zis.getNextEntry()) != null) {
                    if (sCancelRequested) {
                        try {
                            zis.closeEntry();
                        } catch (Exception ignored) {
                            // Best effort.
                        }
                        cancel("Import cancelled.");
                        try {
                            zis.close();
                        } catch (Exception ignored) {
                            // Best effort.
                        }
                        return;
                    }
                    String routed = routeZipEntry(entry.getName());
                    if (routed == null) {
                        try {
                            zis.closeEntry();
                        } catch (Exception ignored) {
                            // Best effort.
                        }
                        continue;
                    }
                    File destFile = new File(destRootDir, routed);
                    // Strict zip-slip protection.
                    String destCanonical;
                    try {
                        destCanonical = destFile.getCanonicalPath();
                    } catch (Exception e) {
                        try {
                            zis.closeEntry();
                        } catch (Exception ignored) {
                            // Best effort.
                        }
                        continue;
                    }
                    if (!destCanonical.startsWith(destRootCanonical + File.separator)) {
                        try {
                            zis.closeEntry();
                        } catch (Exception ignored) {
                            // Best effort.
                        }
                        continue;
                    }
                    index++;
                    String fileName = new File(routed).getName();
                    synchronized (sLock) {
                        sCurrentFile = fileName;
                        if (validTotal > 0) {
                            sStatusMessage = "Extracting " + index + "/" + validTotal + ": " + fileName;
                        } else {
                            sStatusMessage = "Extracting file " + index + ": " + fileName;
                        }
                    }
                    File tmpFile = new File(destFile.getAbsolutePath() + ".brctmp");
                    File parent = destFile.getParentFile();
                    if (parent != null) {
                        parent.mkdirs();
                    }
                    OutputStream out = null;
                    boolean entryOk = false;
                    try {
                        out = new FileOutputStream(tmpFile);
                        int read;
                        while ((read = zis.read(buffer)) >= 0) {
                            if (sCancelRequested) {
                                try {
                                    out.close();
                                } catch (Exception ignored) {
                                    // Best effort.
                                }
                                tmpFile.delete();
                                try {
                                    zis.closeEntry();
                                } catch (Exception ignored) {
                                    // Best effort.
                                }
                                cancel("Import cancelled.");
                                try {
                                    zis.close();
                                } catch (Exception ignored) {
                                    // Best effort.
                                }
                                return;
                            }
                            out.write(buffer, 0, read);
                            synchronized (sLock) {
                                sBytesCopied += read;
                            }
                        }
                        out.flush();
                        entryOk = true;
                    } catch (IOException e) {
                        if (sCancelRequested) {
                            cancel("Import cancelled.");
                            if (out != null) {
                                try {
                                    out.close();
                                } catch (Exception ignored) {
                                    // Best effort.
                                }
                            }
                            tmpFile.delete();
                            try {
                                zis.closeEntry();
                            } catch (Exception ignored) {
                                // Best effort.
                            }
                            try {
                                zis.close();
                            } catch (Exception ignored) {
                                // Best effort.
                            }
                            return;
                        }
                        fail("Could not extract " + fileName + ": " + e.getMessage());
                        if (out != null) {
                            try {
                                out.close();
                            } catch (Exception ignored) {
                                // Best effort.
                            }
                        }
                        tmpFile.delete();
                        try {
                            zis.closeEntry();
                        } catch (Exception ignored) {
                            // Best effort.
                        }
                        try {
                            zis.close();
                        } catch (Exception ignored) {
                            // Best effort.
                        }
                        return;
                    } finally {
                        if (out != null && entryOk) {
                            try {
                                out.close();
                            } catch (Exception ignored) {
                                // Rename check below decides success.
                            }
                        }
                    }
                    if (out != null && !entryOk) {
                        try {
                            out.close();
                        } catch (Exception ignored) {
                            // Best effort.
                        }
                    }
                    try {
                        zis.closeEntry();
                    } catch (Exception ignored) {
                        // Best effort.
                    }
                    if (!entryOk) {
                        tmpFile.delete();
                        continue;
                    }
                    if (destFile.exists()) {
                        if (!tmpFile.renameTo(destFile)) {
                            destFile.delete();
                            if (!tmpFile.renameTo(destFile)) {
                                tmpFile.delete();
                                fail("Could not install " + fileName + ".");
                                try {
                                    zis.close();
                                } catch (Exception ignored) {
                                    // Best effort.
                                }
                                return;
                            }
                        }
                    } else {
                        if (!tmpFile.renameTo(destFile)) {
                            tmpFile.delete();
                            fail("Could not install " + fileName + ".");
                            try {
                                zis.close();
                            } catch (Exception ignored) {
                                // Best effort.
                            }
                            return;
                        }
                    }
                    synchronized (sLock) {
                        sFilesCopied++;
                    }
                    if (routed.startsWith("Languages/")) {
                        langCount++;
                    } else {
                        assetsCount++;
                    }
                }
            } catch (IOException e) {
                if (sCancelRequested) {
                    cancel("Import cancelled.");
                } else {
                    fail("Could not read zip: " + (e.getMessage() != null ? e.getMessage() : e.toString()));
                }
                try {
                    zis.close();
                } catch (Exception ignored) {
                    // Best effort.
                }
                return;
            }
            try {
                zis.close();
            } catch (Exception ignored) {
                // Best effort.
            }
            if (sCancelRequested) {
                cancel("Import cancelled.");
                return;
            }
            if (assetsCount + langCount <= 0) {
                fail("No valid BRC asset files found in the selected zip. "
                        + "Expected Assets/ bundles and Languages/*.fods.");
                return;
            }
            synchronized (sLock) {
                sState = STATE_DONE;
                sCurrentFile = "";
                sStatusMessage = "Imported " + assetsCount + " asset file(s) and "
                        + langCount + " language file(s).";
            }
        } catch (Exception e) {
            fail("Import failed: " + (e.getMessage() != null ? e.getMessage() : e.toString()));
        }
    }

    /**
     * Read only the ZIP central directory at the end of a seekable SAF file
     * descriptor (~2 ms even on a 1.5 GB archive) to count routable BRC entries.
     *
     * <p>Returns:
     * <ul>
     *   <li>{@code > 0}: exact count of valid BRC entries;</li>
     *   <li>{@code 0}: valid ZIP central directory with zero BRC entries;</li>
     *   <li>{@code -1}: non-seekable provider or ZIP64/unrecognized layout — caller
     *       should fall back to single-pass streaming extraction immediately.</li>
     * </ul>
     */
    private static int countZipEntriesFast(ContentResolver resolver, Uri fileUri) {
        ParcelFileDescriptor pfd = null;
        FileInputStream fis = null;
        try {
            pfd = resolver.openFileDescriptor(fileUri, "r");
            if (pfd == null) {
                return -1;
            }
            fis = new FileInputStream(pfd.getFileDescriptor());
            FileChannel ch = fis.getChannel();
            long fileSize = ch.size();
            if (fileSize < 22L) {
                return -1;
            }

            // EOCD is at most 22 bytes + 65535-byte comment from the end of the file.
            int tailLen = (int) Math.min(fileSize, 65557L);
            ByteBuffer tail = ByteBuffer.allocate(tailLen);
            tail.order(ByteOrder.LITTLE_ENDIAN);
            long tailStart = fileSize - tailLen;
            if (!readFully(ch, tail, tailStart)) {
                return -1;
            }

            int eocdOffset = -1;
            for (int i = tailLen - 22; i >= 0; i--) {
                if (tail.getInt(i) == 0x06054b50) {
                    int commentLen = tail.getShort(i + 20) & 0xFFFF;
                    if (i + 22 + commentLen == tailLen) {
                        eocdOffset = i;
                        break;
                    }
                }
            }
            if (eocdOffset < 0) {
                return -1;
            }

            int totalEntries = tail.getShort(eocdOffset + 10) & 0xFFFF;
            long cdSize = tail.getInt(eocdOffset + 12) & 0xFFFFFFFFL;
            long cdOffset = tail.getInt(eocdOffset + 16) & 0xFFFFFFFFL;
            // ZIP64 sentinel values: fall back cleanly to single-pass streaming.
            if (totalEntries == 0xFFFF || cdSize == 0xFFFFFFFFL || cdOffset == 0xFFFFFFFFL) {
                return -1;
            }
            if (cdSize <= 0L || cdSize > 8L * 1024L * 1024L || cdOffset + cdSize > fileSize) {
                return -1;
            }

            ByteBuffer cd = ByteBuffer.allocate((int) cdSize);
            cd.order(ByteOrder.LITTLE_ENDIAN);
            if (!readFully(ch, cd, cdOffset)) {
                return -1;
            }

            int count = 0;
            int pos = 0;
            byte[] cdBytes = cd.array();
            for (int e = 0; e < totalEntries && pos + 46 <= cdBytes.length; e++) {
                if (sCancelRequested) {
                    return -1;
                }
                if (cd.getInt(pos) != 0x02014b50) {
                    return -1;
                }
                int nameLen = cd.getShort(pos + 28) & 0xFFFF;
                int extraLen = cd.getShort(pos + 30) & 0xFFFF;
                int commentLen = cd.getShort(pos + 32) & 0xFFFF;
                if (pos + 46 + nameLen > cdBytes.length) {
                    return -1;
                }
                String name = new String(cdBytes, pos + 46, nameLen, StandardCharsets.UTF_8);
                if (routeZipEntry(name) != null) {
                    count++;
                }
                pos += 46 + nameLen + extraLen + commentLen;
            }
            return count;
        } catch (Exception ignored) {
            return -1;
        } finally {
            if (fis != null) {
                try {
                    fis.close();
                } catch (Exception ignored) {
                    // Best effort.
                }
            }
            if (pfd != null) {
                try {
                    pfd.close();
                } catch (Exception ignored) {
                    // Best effort.
                }
            }
        }
    }

    private static boolean readFully(FileChannel ch, ByteBuffer dst, long position) throws IOException {
        dst.clear();
        long offset = position;
        while (dst.hasRemaining()) {
            int n = ch.read(dst, offset);
            if (n < 0) {
                return false;
            }
            offset += n;
        }
        dst.flip();
        return true;
    }

    /**
     * Route a raw zip entry name to its destination relative path, or null to skip.
     * Strips any single leading wrapper folder prefix (e.g.
     * {@code brc-android-data/Assets/core} to {@code Assets/core}).
     * Accepts {@code Assets/<file>} and {@code Languages/*.fods}; bare files
     * without a prefix route to {@code Assets/} (or {@code Languages/} for
     * {@code *.fods}). Strict zip-slip rejection for {@code ..}, leading
     * {@code /} or {@code \} traversal.
     */
    private static String routeZipEntry(String entryName) {
        if (entryName == null || entryName.length() == 0) {
            return null;
        }
        // Strict zip-slip protection.
        if (entryName.indexOf("..") >= 0
                || entryName.charAt(0) == '/'
                || entryName.indexOf('\\') >= 0) {
            return null;
        }
        String normalized = entryName;
        while (normalized.startsWith("./")) {
            normalized = normalized.substring(2);
        }
        if (normalized.length() == 0 || normalized.charAt(0) == '/') {
            return null;
        }
        // Skip directories.
        if (normalized.charAt(normalized.length() - 1) == '/') {
            return null;
        }
        // Strip a single leading wrapper folder prefix if present.
        int slash = normalized.indexOf('/');
        if (slash >= 0) {
            String first = normalized.substring(0, slash);
            if (!"Assets".equals(first) && !"Languages".equals(first)) {
                normalized = normalized.substring(slash + 1);
                if (normalized.length() == 0) {
                    return null;
                }
                if (normalized.indexOf("..") >= 0
                        || normalized.indexOf('\\') >= 0
                        || normalized.charAt(0) == '/') {
                    return null;
                }
                if (normalized.charAt(normalized.length() - 1) == '/') {
                    return null;
                }
            }
        }
        int lastSlash = normalized.lastIndexOf('/');
        String fileName = (lastSlash >= 0) ? normalized.substring(lastSlash + 1) : normalized;
        if (isIgnorableFileName(fileName)) {
            return null;
        }
        if (normalized.startsWith("Assets/")) {
            String rest = normalized.substring("Assets/".length());
            if (rest.length() == 0 || rest.indexOf('/') >= 0) {
                return null; // Flat Assets/ only; no nested dirs.
            }
            if (fileName.toLowerCase().endsWith(".fods")) {
                return "Languages/" + fileName;
            }
            return "Assets/" + fileName;
        }
        if (normalized.startsWith("Languages/")) {
            String rest = normalized.substring("Languages/".length());
            if (rest.length() == 0 || rest.indexOf('/') >= 0) {
                return null;
            }
            if (!fileName.toLowerCase().endsWith(".fods")) {
                return null;
            }
            return "Languages/" + fileName;
        }
        // Bare file at zip root (no prefix): route by extension.
        if (slash < 0) {
            if (fileName.toLowerCase().endsWith(".fods")) {
                return "Languages/" + fileName;
            }
            return "Assets/" + fileName;
        }
        return null;
    }

    // ------------------------------------------------------------------
    // State helpers (caller holds no lock; each takes sLock).
    // ------------------------------------------------------------------

    private static void fail(String message) {
        synchronized (sLock) {
            sState = STATE_ERROR;
            sStatusMessage = (message != null && message.length() > 0) ? message : "Import failed.";
        }
    }

    private static void cancel(String message) {
        // Clean up any half-written .brctmp in the destination tree is handled
        // by the copy sites; here only the state transition is recorded.
        synchronized (sLock) {
            sState = STATE_CANCELLED;
            sStatusMessage = (message != null && message.length() > 0) ? message : "Import cancelled.";
        }
    }
}
