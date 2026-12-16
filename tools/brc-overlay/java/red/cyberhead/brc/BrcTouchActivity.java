package red.cyberhead.brc;

import android.app.AlertDialog;
import android.content.DialogInterface;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.Process;
import android.os.SystemClock;
import android.provider.OpenableColumns;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewParent;
import android.widget.FrameLayout;
import android.widget.Toast;

import com.unity3d.player.UnityPlayerActivity;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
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

public class BrcTouchActivity extends UnityPlayerActivity {
    public static final int AXIS_MENU_X = 0;
    public static final int AXIS_MENU_Y = 1;
    public static final int AXIS_MOVE_X = 5;
    public static final int AXIS_MOVE_Y = 6;
    public static final int AXIS_CAMERA_X = 13;
    public static final int AXIS_CAMERA_Y = 14;

    private static final int REQ_SAVE_EXPORT = 0x5A01;
    private static final int REQ_SAVE_IMPORT = 0x5A02;
    private static final boolean DEFAULT_EXTERNAL_FILES = false;

    private static boolean nativeLoaded = false;
    static {
        try {
            System.loadLibrary("brcoverlay");
            nativeLoaded = true;
        } catch (Throwable ignored) {
            nativeLoaded = false;
        }
    }

    private static native boolean nativeIsIl2CppReady();
    private static native void nativeSetVirtualEnabled(boolean enabled);
    private static native void nativeSetVirtualAxis(int axisId, float value);
    private static native void nativeSetMouseHookEnabled(boolean enabled);
    private static native void nativeAddCameraDelta(float dx, float dy);
    private static native void nativeResetCameraDelta();
    private static native int nativeGetMouseHookDiag();

    private TouchControlsView touchOverlay;
    private long createdAtMs = 0L;
    private boolean bridgeConfirmed = false;
    private boolean virtualMouseInit = false;
    private float virtualMouseX = 0f;
    private float virtualMouseY = 0f;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        createdAtMs = SystemClock.uptimeMillis();
        super.onCreate(savedInstanceState);
        touchOverlay = new TouchControlsView(this);
        getWindow().addContentView(
            touchOverlay,
            new ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
        );
    }

    @Override
    protected void onPause() {
        if (touchOverlay != null) touchOverlay.releaseAll();
        super.onPause();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        if (!hasFocus && touchOverlay != null) touchOverlay.releaseAll();
        super.onWindowFocusChanged(hasFocus);
    }

    private static boolean hasBrFiles(File dir) {
        if (dir == null || !dir.isDirectory()) return false;
        File[] list = dir.listFiles();
        if (list == null) return false;
        for (File f : list) {
            if (f.isFile() && isBrcSaveFileName(f.getName())) return true;
        }
        return false;
    }

    private static boolean isBrcSaveFileName(String name) {
        if (name == null) return false;
        String lower = name.toLowerCase(Locale.US);
        if (lower.startsWith("._") || lower.startsWith(".")) return false;
        int dot = lower.lastIndexOf('.');
        if (dot <= 0) return false;
        String ext = lower.substring(dot);
        return ext.equals(".brp") || ext.equals(".brps") || ext.equals(".bra")
            || ext.equals(".brss") || ext.equals(".brs");
    }

    File resolveSaveDataDir() {
        File extRoot = getExternalFilesDir(null);
        File extSave = extRoot != null ? new File(extRoot, "SaveData") : null;
        File intSave = new File(getFilesDir(), "SaveData");

        if (hasBrFiles(extSave)) return extSave;
        if (hasBrFiles(intSave)) return intSave;
        if (extSave != null && extSave.isDirectory()) return extSave;
        if (intSave.isDirectory()) return intSave;
        return (DEFAULT_EXTERNAL_FILES && extSave != null) ? extSave : intSave;
    }

    List<File> listSaveFiles() {
        List<File> out = new ArrayList<>();
        File dir = resolveSaveDataDir();
        if (dir != null && dir.isDirectory()) {
            File[] files = dir.listFiles();
            if (files != null) {
                for (File f : files) {
                    if (f.isFile() && isBrcSaveFileName(f.getName())) {
                        out.add(f);
                    }
                }
            }
        }
        return out;
    }

    void launchSaveExport() {
        List<File> files = listSaveFiles();
        if (files.isEmpty()) {
            Toast.makeText(this, "Сейвы ещё не созданы (папка SaveData пуста)", Toast.LENGTH_LONG).show();
            return;
        }
        String ts = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date());
        Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("application/zip");
        intent.putExtra(Intent.EXTRA_TITLE, "brc-saves-" + ts + ".zip");
        try {
            startActivityForResult(intent, REQ_SAVE_EXPORT);
        } catch (Throwable t) {
            Toast.makeText(this, "Не удалось открыть выбор файла: " + t.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    void launchSaveImport() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        try {
            startActivityForResult(intent, REQ_SAVE_IMPORT);
        } catch (Throwable t) {
            Toast.makeText(this, "Не удалось открыть выбор файла: " + t.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode == REQ_SAVE_EXPORT) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                handleSaveExport(data.getData());
            }
            return;
        }
        if (requestCode == REQ_SAVE_IMPORT) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                handleSaveImport(data.getData());
            }
            return;
        }
        super.onActivityResult(requestCode, resultCode, data);
    }

    private void handleSaveExport(Uri uri) {
        List<File> files = listSaveFiles();
        if (files.isEmpty()) {
            Toast.makeText(this, "Нет файлов для экспорта", Toast.LENGTH_SHORT).show();
            return;
        }
        try (OutputStream os = getContentResolver().openOutputStream(uri);
             ZipOutputStream zos = new ZipOutputStream(os)) {
            byte[] buf = new byte[16384];
            int count = 0;
            for (File f : files) {
                ZipEntry ze = new ZipEntry("SaveData/" + f.getName());
                ze.setTime(f.lastModified());
                zos.putNextEntry(ze);
                try (FileInputStream fis = new FileInputStream(f)) {
                    int n;
                    while ((n = fis.read(buf)) > 0) zos.write(buf, 0, n);
                }
                zos.closeEntry();
                count++;
            }
            zos.finish();
            Toast.makeText(this, "Экспортировано файлов: " + count, Toast.LENGTH_LONG).show();
        } catch (Throwable t) {
            Toast.makeText(this, "Ошибка экспорта: " + t.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    private String queryDisplayName(Uri uri) {
        try (Cursor c = getContentResolver().query(uri, new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                return c.getString(0);
            }
        } catch (Throwable ignored) { }
        String last = uri.getLastPathSegment();
        return last != null ? new File(last).getName() : "";
    }

    private static void writeStreamAtomic(InputStream in, File target) throws Exception {
        File parent = target.getParentFile();
        if (parent != null && !parent.exists()) parent.mkdirs();
        File tmp = new File(parent, target.getName() + ".tmp");
        try (FileOutputStream fos = new FileOutputStream(tmp)) {
            byte[] buf = new byte[16384];
            int n;
            while ((n = in.read(buf)) > 0) {
                fos.write(buf, 0, n);
            }
            fos.getFD().sync();
        }
        if (target.exists()) target.delete();
        if (!tmp.renameTo(target)) {
            try (FileInputStream fis = new FileInputStream(tmp);
                 FileOutputStream fos = new FileOutputStream(target)) {
                byte[] buf = new byte[16384];
                int n;
                while ((n = fis.read(buf)) > 0) fos.write(buf, 0, n);
            }
            tmp.delete();
        }
    }

    private void handleSaveImport(Uri uri) {
        File saveDir = resolveSaveDataDir();
        if (!saveDir.exists()) saveDir.mkdirs();

        String pickedName = queryDisplayName(uri);
        int imported = 0;
        StringBuilder names = new StringBuilder();

        try {
            if (isBrcSaveFileName(pickedName)) {
                String safeName = new File(pickedName).getName();
                try (InputStream is = getContentResolver().openInputStream(uri)) {
                    writeStreamAtomic(is, new File(saveDir, safeName));
                    imported = 1;
                    names.append(safeName);
                }
            } else {
                try (InputStream is = getContentResolver().openInputStream(uri);
                     ZipInputStream zis = new ZipInputStream(is)) {
                    ZipEntry ze;
                    while ((ze = zis.getNextEntry()) != null) {
                        if (ze.isDirectory()) { zis.closeEntry(); continue; }
                        String entryPath = ze.getName().replace('\\', '/');
                        if (entryPath.contains("__MACOSX")) { zis.closeEntry(); continue; }
                        String baseName = new File(entryPath).getName();
                        if (!isBrcSaveFileName(baseName)) { zis.closeEntry(); continue; }
                        writeStreamAtomic(zis, new File(saveDir, baseName));
                        if (imported > 0) names.append(", ");
                        names.append(baseName);
                        imported++;
                        zis.closeEntry();
                    }
                }
            }
        } catch (Throwable t) {
            Toast.makeText(this, "Ошибка импорта: " + t.getMessage(), Toast.LENGTH_LONG).show();
            return;
        }

        if (imported == 0) {
            new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("Сейвы не найдены")
                .setMessage("В выбранном файле нет .brp / .brps / .bra / .brss / .brs файлов Bomb Rush Cyberfunk.")
                .setPositiveButton("ОК", null)
                .show();
            return;
        }

        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Импорт завершён (" + imported + " файл.)")
            .setMessage("Загружены: " + names.toString() + "\n\nПерезапустить игру сейчас, чтобы автосейв при выходе не перезаписал новый прогресс?")
            .setCancelable(false)
            .setPositiveButton("Перезапустить", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    restartGame();
                }
            })
            .setNegativeButton("Позже", null)
            .show();
    }

    void restartGame() {
        try {
            Intent launch = getPackageManager().getLaunchIntentForPackage(getPackageName());
            if (launch != null) {
                launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
                startActivity(launch);
            }
        } catch (Throwable ignored) { }
        Process.killProcess(Process.myPid());
        System.exit(0);
    }

    private SurfaceView findSurfaceView(View v) {
        if (v instanceof SurfaceView) return (SurfaceView) v;
        if (v instanceof ViewGroup) {
            ViewGroup vg = (ViewGroup) v;
            for (int i = 0; i < vg.getChildCount(); i++) {
                SurfaceView found = findSurfaceView(vg.getChildAt(i));
                if (found != null) return found;
            }
        }
        return null;
    }

    public static int[] computeDisplayDims(int screenW, int screenH, int aspectIdx, int scalePct) {
        if (screenW <= 0 || screenH <= 0) return new int[] { 1280, 720, 1280, 720 };
        float targetAspect;
        if (aspectIdx == 1) targetAspect = 16f / 9f;
        else if (aspectIdx == 2) targetAspect = 16f / 10f;
        else if (aspectIdx == 3) targetAspect = 4f / 3f;
        else if (aspectIdx == 4) targetAspect = 5f / 4f;
        else if (aspectIdx == 5) targetAspect = 21f / 9f;
        else targetAspect = (float) screenW / (float) screenH;

        int boxW, boxH;
        float screenAspect = (float) screenW / (float) screenH;
        if (aspectIdx == 0) {
            boxW = screenW;
            boxH = screenH;
        } else if (screenAspect >= targetAspect) {
            boxH = screenH;
            boxW = Math.round(screenH * targetAspect);
        } else {
            boxW = screenW;
            boxH = Math.round(screenW / targetAspect);
        }
        boxW = Math.max(320, Math.min(screenW, boxW)) & ~1;
        boxH = Math.max(240, Math.min(screenH, boxH)) & ~1;

        float sc = Math.max(25, Math.min(100, scalePct)) / 100f;
        int renderW = Math.max(320, Math.round(boxW * sc)) & ~1;
        int renderH = Math.max(240, Math.round(boxH * sc)) & ~1;
        return new int[] { boxW, boxH, renderW, renderH };
    }

    void applyDisplayMode(int screenW, int screenH, int aspectIdx, int scalePct, boolean stretch) {
        try {
            if (mUnityPlayer == null || screenW <= 0 || screenH <= 0) return;
            ViewParent parent = mUnityPlayer.getParent();
            if (parent instanceof View) {
                ((View) parent).setBackgroundColor(0xFF000000);
            }

            int[] dims = computeDisplayDims(screenW, screenH, aspectIdx, scalePct);
            int boxW = dims[0], boxH = dims[1], renderW = dims[2], renderH = dims[3];

            FrameLayout.LayoutParams lp;
            if (aspectIdx == 0 || stretch) {
                lp = new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    Gravity.CENTER
                );
            } else {
                lp = new FrameLayout.LayoutParams(boxW, boxH, Gravity.CENTER);
            }
            mUnityPlayer.setLayoutParams(lp);
            mUnityPlayer.requestLayout();

            SurfaceView sv = findSurfaceView(mUnityPlayer);
            if (sv != null) {
                SurfaceHolder holder = sv.getHolder();
                if (holder != null) {
                    if (aspectIdx == 0 && scalePct >= 100) {
                        holder.setSizeFromLayout();
                    } else {
                        holder.setFixedSize(renderW, renderH);
                    }
                }
                sv.requestLayout();
            }
        } catch (Throwable ignored) { }
    }

    boolean isBridgeReady() {
        if (!nativeLoaded) return false;
        if (bridgeConfirmed) return true;
        if (SystemClock.uptimeMillis() - createdAtMs < 5000L) return false;
        try {
            bridgeConfirmed = nativeIsIl2CppReady();
            return bridgeConfirmed;
        } catch (Throwable t) {
            return false;
        }
    }

    void setVirtualEnabled(boolean enabled) {
        if (!isBridgeReady()) return;
        try {
            nativeSetVirtualEnabled(enabled);
        } catch (Throwable ignored) { }
    }

    void setVirtualAxis(int axisId, float value) {
        if (!isBridgeReady()) return;
        try {
            nativeSetVirtualAxis(axisId, value);
        } catch (Throwable ignored) { }
    }

    void setMouseHookEnabled(boolean enabled) {
        if (enabled && !isBridgeReady()) return;
        try {
            nativeSetMouseHookEnabled(enabled);
        } catch (Throwable ignored) { }
    }

    void addCameraDelta(float dx, float dy) {
        if (!isBridgeReady()) return;
        try {
            nativeAddCameraDelta(dx, dy);
        } catch (Throwable ignored) { }
    }

    void resetCameraDelta() {
        if (!nativeLoaded) return;
        try {
            nativeResetCameraDelta();
        } catch (Throwable ignored) { }
    }

    int getMouseHookDiag() {
        if (!nativeLoaded) return -1;
        try {
            return nativeGetMouseHookDiag();
        } catch (Throwable t) {
            return -2;
        }
    }

    private void initVirtualMouse() {
        if (!virtualMouseInit && mUnityPlayer != null
                && mUnityPlayer.getWidth() > 0 && mUnityPlayer.getHeight() > 0) {
            virtualMouseX = mUnityPlayer.getWidth() * 0.5f;
            virtualMouseY = mUnityPlayer.getHeight() * 0.5f;
            virtualMouseInit = true;
        }
    }

    void sendKey(int keyCode, boolean down) {
        if (mUnityPlayer == null) return;
        long now = SystemClock.uptimeMillis();
        int action = down ? KeyEvent.ACTION_DOWN : KeyEvent.ACTION_UP;
        KeyEvent ev = new KeyEvent(
            now, now, action, keyCode, 0, 0,
            KeyCharacterMap.VIRTUAL_KEYBOARD, 0,
            KeyEvent.FLAG_FROM_SYSTEM,
            InputDevice.SOURCE_KEYBOARD
        );
        if (down) {
            if (!mUnityPlayer.onKeyDown(keyCode, ev)) {
                mUnityPlayer.injectEvent(ev);
            }
        } else {
            if (!mUnityPlayer.onKeyUp(keyCode, ev)) {
                mUnityPlayer.injectEvent(ev);
            }
        }
    }

    void moveMouseBy(float dx, float dy) {
        try {
            if (mUnityPlayer == null || mUnityPlayer.getWidth() <= 0 || mUnityPlayer.getHeight() <= 0) return;
            initVirtualMouse();
            virtualMouseX += dx;
            virtualMouseY += dy;
            long now = SystemClock.uptimeMillis();
            MotionEvent.PointerProperties pp = new MotionEvent.PointerProperties();
            pp.id = 0;
            pp.toolType = MotionEvent.TOOL_TYPE_MOUSE;
            MotionEvent.PointerCoords pc = new MotionEvent.PointerCoords();
            pc.x = virtualMouseX;
            pc.y = virtualMouseY;
            pc.pressure = 0f;
            pc.size = 1f;
            MotionEvent ev = MotionEvent.obtain(
                now, now,
                MotionEvent.ACTION_HOVER_MOVE,
                1, new MotionEvent.PointerProperties[] { pp },
                new MotionEvent.PointerCoords[] { pc },
                0, 0, 1f, 1f, 0, 0,
                InputDevice.SOURCE_MOUSE, 0
            );
            if (!mUnityPlayer.onGenericMotionEvent(ev)) {
                mUnityPlayer.injectEvent(ev);
            }
            ev.recycle();
        } catch (Throwable ignored) { }
    }

    void sendMouseButton(int button, boolean down) {
        try {
            if (mUnityPlayer == null) return;
            initVirtualMouse();
            long now = SystemClock.uptimeMillis();
            MotionEvent.PointerProperties pp = new MotionEvent.PointerProperties();
            pp.id = 0;
            pp.toolType = MotionEvent.TOOL_TYPE_MOUSE;
            MotionEvent.PointerCoords pc = new MotionEvent.PointerCoords();
            pc.x = (mUnityPlayer != null && mUnityPlayer.getWidth() > 0) ? (mUnityPlayer.getWidth() * 0.5f) : 500f;
            pc.y = (mUnityPlayer != null && mUnityPlayer.getHeight() > 0) ? (mUnityPlayer.getHeight() * 0.5f) : 300f;
            pc.pressure = down ? 1f : 0f;
            pc.size = 1f;
            MotionEvent ev = MotionEvent.obtain(
                now, now,
                down ? MotionEvent.ACTION_DOWN : MotionEvent.ACTION_UP,
                1, new MotionEvent.PointerProperties[] { pp },
                new MotionEvent.PointerCoords[] { pc },
                0, down ? button : 0, 1f, 1f, 0, 0,
                InputDevice.SOURCE_MOUSE, 0
            );
            mUnityPlayer.injectEvent(ev);
            ev.recycle();
        } catch (Throwable ignored) { }
    }
}
