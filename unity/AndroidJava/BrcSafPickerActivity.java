package com.teamreptile.brc;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;

import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/**
 * Transparent, non-exported helper Activity for the BRC SAF import and save
 * backup/restore flows.
 *
 * <p>Launched by {@link BrcSafImporter#launchFolderPicker} /
 * {@link BrcSafImporter#launchZipPicker} / {@link BrcSaveBackup#launchExportPicker}
 * / {@link BrcSaveBackup#launchImportPicker} with extra {@code mode} set to
 * {@code "folder"}, {@code "zip"}, {@code "save_export"} or
 * {@code "save_import"}. Immediately forwards to the matching system picker and
 * dispatches the result back to the owning helper.
 *
 * <p>Manifest contract (see {@code AndroidManifestGameMode.cs}):
 * {@code android:exported="false"},
 * {@code android:excludeFromRecents="true"},
 * {@code android:theme="@android:style/Theme.Translucent.NoTitleBar"},
 * {@code android:configChanges="orientation|screenSize|keyboardHidden|keyboard|navigation"}.
 * NOTE: {@code android:noHistory="true"} must NOT be set — on Android, a parent
 * Activity with {@code noHistory="true"} that calls
 * {@code startActivityForResult()} is finished immediately and
 * {@code onActivityResult()} is DROPPED. This Activity calls
 * {@code finish()} explicitly in {@code onActivityResult()} and in every error
 * catch instead.
 *
 * <p>Pure framework only ({@code android.*} / {@code java.*}), API 24+.
 */
public final class BrcSafPickerActivity extends Activity {
    private static final int REQUEST_PICK_FOLDER = 1001;
    private static final int REQUEST_PICK_ZIP = 1002;
    private static final int REQUEST_CREATE_SAVE_ZIP = 1003;
    private static final int REQUEST_PICK_SAVE_ZIP = 1004;
    private static final String EXTRA_MODE = "mode";

    private boolean mLaunched = false;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (savedInstanceState != null) {
            mLaunched = savedInstanceState.getBoolean("launched", false);
        }
        // Guard against duplicate launch on configuration change / recreation.
        if (mLaunched) {
            finish();
            return;
        }
        mLaunched = true;

        String mode = null;
        try {
            mode = getIntent().getStringExtra(EXTRA_MODE);
        } catch (Exception ignored) {
            mode = null;
        }
        if (mode == null) {
            mode = "folder";
        }
        try {
            if ("zip".equals(mode)) {
                launchZipPicker();
            } else if ("save_export".equals(mode)) {
                launchSaveExportPicker();
            } else if ("save_import".equals(mode)) {
                launchSaveImportPicker();
            } else {
                launchFolderPicker();
            }
        } catch (Exception e) {
            if ("save_export".equals(mode) || "save_import".equals(mode)) {
                BrcSaveBackup.onPickerError("Could not open save picker: "
                        + (e.getMessage() != null ? e.getMessage() : e.toString()));
            } else {
                BrcSafImporter.onPickerError("Could not open file picker: "
                        + (e.getMessage() != null ? e.getMessage() : e.toString()));
            }
            finish();
        }
    }

    @Override
    protected void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        outState.putBoolean("launched", mLaunched);
    }

    private void launchFolderPicker() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
                | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
        startActivityForResult(intent, REQUEST_PICK_FOLDER);
    }

    private void launchZipPicker() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        // "*/*" + EXTRA_MIME_TYPES ensures file pickers never grey out .zip
        // files on OEM devices.
        intent.setType("*/*");
        intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {
                "application/zip",
                "application/x-zip-compressed",
                "application/octet-stream"
        });
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        startActivityForResult(intent, REQUEST_PICK_ZIP);
    }

    private void launchSaveExportPicker() {
        Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("application/zip");
        String timestamp = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date());
        intent.putExtra(Intent.EXTRA_TITLE, "brc-saves-" + timestamp + ".zip");
        intent.addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                | Intent.FLAG_GRANT_READ_URI_PERMISSION);
        startActivityForResult(intent, REQUEST_CREATE_SAVE_ZIP);
    }

    private void launchSaveImportPicker() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {
                "application/zip",
                "application/x-zip-compressed",
                "application/octet-stream"
        });
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        startActivityForResult(intent, REQUEST_PICK_SAVE_ZIP);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        boolean isSavePicker = requestCode == REQUEST_CREATE_SAVE_ZIP
                || requestCode == REQUEST_PICK_SAVE_ZIP;
        if (requestCode == REQUEST_PICK_FOLDER || requestCode == REQUEST_PICK_ZIP
                || isSavePicker) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                Uri uri = data.getData();
                int persistFlags = (requestCode == REQUEST_CREATE_SAVE_ZIP)
                        ? Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                        : Intent.FLAG_GRANT_READ_URI_PERMISSION;
                // Some providers do not support persistable grants — never crash.
                try {
                    getContentResolver().takePersistableUriPermission(uri, persistFlags);
                } catch (SecurityException ignored) {
                    // Provider does not support persistable grants; the one-shot
                    // grant from the picker intent is still valid for this process.
                } catch (Exception ignored) {
                    // Never crash on provider quirks.
                }
                if (requestCode == REQUEST_PICK_FOLDER) {
                    BrcSafImporter.onFolderPicked(this, uri);
                } else if (requestCode == REQUEST_PICK_ZIP) {
                    BrcSafImporter.onZipPicked(this, uri);
                } else if (requestCode == REQUEST_CREATE_SAVE_ZIP) {
                    BrcSaveBackup.onSaveExportPicked(this, uri);
                } else {
                    BrcSaveBackup.onSaveImportPicked(this, uri);
                }
            } else if (isSavePicker) {
                BrcSaveBackup.onPickerCancelled();
            } else {
                BrcSafImporter.onPickerCancelled();
            }
            finish();
        }
    }
}
