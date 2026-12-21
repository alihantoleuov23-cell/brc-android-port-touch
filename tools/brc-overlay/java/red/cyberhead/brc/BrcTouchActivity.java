package red.cyberhead.brc;

import android.content.DialogInterface;
import android.content.ClipData;
import android.content.ContentValues;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Matrix;
import android.graphics.Rect;
import android.net.Uri;
import android.os.Bundle;
import android.os.Build;
import android.os.Environment;
import android.os.Process;
import android.os.SystemClock;
import android.provider.MediaStore;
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

import java.io.ByteArrayOutputStream;
import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

import org.json.JSONArray;
import org.json.JSONObject;

public class BrcTouchActivity extends UnityPlayerActivity {
    public static final int AXIS_MENU_X = 0;
    public static final int AXIS_MENU_Y = 1;
    public static final int AXIS_MOVE_X = 5;
    public static final int AXIS_MOVE_Y = 6;
    public static final int AXIS_CAMERA_X = 13;
    public static final int AXIS_CAMERA_Y = 14;

    public static final int BTN_MENU_CONFIRM = 2;
    public static final int BTN_MENU_CANCEL = 3;
    public static final int BTN_PAUSE = 4;
    public static final int BTN_JUMP = 7;
    public static final int BTN_SLIDE = 8;
    public static final int BTN_SPRAY = 10;
    public static final int BTN_STYLE = 11;
    public static final int BTN_TRICK2 = 12;
    public static final int BTN_TRICK1 = 15;
    public static final int BTN_WALK = 16;
    public static final int BTN_DANCE = 17;
    public static final int BTN_BOOST = 18;
    public static final int BTN_PHONE_SELECT = 19;
    public static final int BTN_PHONE_RETURN = 20;
    public static final int BTN_PHONE_UP = 21;
    public static final int BTN_PHONE_RIGHT = 29;
    public static final int BTN_PHONE_DOWN = 56;
    public static final int BTN_PHONE_LEFT = 57;
    public static final int BTN_MENU_SKIP = 64;
    public static final int BTN_TRICK3 = 65;

    public static final int UI_STATE_UNKNOWN = 0;
    public static final int UI_STATE_MENU = 1;
    public static final int UI_STATE_TITLE = 2;
    public static final int UI_STATE_SEQUENCE = 3;
    public static final int UI_STATE_GAMEPLAY = 4;

    private static final int REQ_SAVE_EXPORT = 0x5A01;
    private static final int REQ_SAVE_IMPORT = 0x5A02;
    private static final int REQ_MOD_IMPORT = 0x5A03;
    private static final int REQ_MUSIC_IMPORT = 0x5A04;
    private static final int REQ_SKIN_IMPORT = 0x5A05;
    private static final int REQ_DIAG_EXPORT = 0x5A06;
    private static final boolean DEFAULT_EXTERNAL_FILES = false;

    static boolean nativeLoaded = false;
    static String nativeLoadError = null;
    static {
        try {
            System.loadLibrary("brcoverlay");
            nativeLoaded = true;
        } catch (Throwable t) {
            nativeLoaded = false;
            nativeLoadError = String.valueOf(t);
        }
    }

    private static native boolean nativeIsIl2CppReady();
    private static native void nativeSetVirtualEnabled(boolean enabled);
    private static native void nativeSetVirtualAxis(int axisId, float value);
    private static native void nativeSetVirtualButton(int actionId, boolean down);
    private static native void nativeSetMouseHookEnabled(boolean enabled);
    private static native void nativeAddCameraDelta(float dx, float dy);
    private static native void nativeResetCameraDelta();
    private static native int nativeGetMouseHookDiag();
    private static native long nativeGetUnityFpsPacked();
    private static native void nativeSetModConfig(float fov, int infBoost, float speedMult, float jumpMult, int noPolice);
    private static native void nativeSetGraphicsConfig(
            int targetFps, int vsync, int msaa, int shadows, int shadowRes, int shadowCascades,
            float shadowDist, float lodBias, int aniso, int maxQueued, int postProcess,
            int dynBones, float farClip);
    private static native String nativeGetGraphicsInfo();
    private static native void nativeSetRenderResolution(int width, int height);
    private static native void nativeQueueCustomMusic(String uri, String title, int audioType, boolean playNow);
    private static native void nativeNextMusicTrack();
    private static native void nativePrevMusicTrack();
    private static native void nativeClearMusicTracks();
    private static native String nativeGetCurrentMusicTitle();
    private static native String nativeGetPersistentDataPath();
    private static native String nativeLoadModLibrary(String soPath);
    private static native void nativeClearVirtualButtons();
    private static native int nativeGetUiState();
    private static native void nativeSetPlayerLook(int characterId, int outfitId, int moveStyleId);
    private static native void nativeApplySkinFile(String path, String prefabName, String meshName, String texName, String activeRends);
    private static native void nativeApplySkinFileEx(String path, String prefabName, String meshName, String texName, String activeRends, int outfitId);
    private static native void nativeSetBoundSkin(int charId, String path, String prefabName, String meshName, String texName, String activeRends);
    private static native void nativeSetBoundSkinEx(int charId, String path, String prefabName, String meshName, String texName, String activeRends, int outfitId);
    private static native void nativeSetSkinOutfit(int outfitId);
    private static native void nativeClearBoundSkins();
    private static native int nativeGetSkinDiag();
    private static native String nativeGetSkinError();
    private static native String nativeConvertCbb(String inPath, String outDir);
    private static native void nativeClearSkin();
    private static native void nativeSetBoostVfxConfig(int hideVfx, float offY, float offZ);
    private static native void nativeSetSkinTunerConfig(
        float rootY, float rootZ, float rootScale, float rootYaw,
        float lpx, float lpy, float lpz, float lrx, float lry, float lrz, float lsc,
        float rpx, float rpy, float rpz, float rrx, float rry, float rrz, float rsc);
    private static native void nativeSetSkinTunerAll(float[] vals);
    private static native void nativeSetTunerGizmoActive(boolean active, int selectedObj);
    private static native boolean nativeGetTunerAnchors(float[] outArr);
    private static native void nativeSetDiagRecording(boolean enabled, String logPath);
    private static native boolean nativeIsDiagRecording();
    private static native void nativeLogDiagEvent(String tag, String msg);
    private static native int nativeRepairSkinBundle(String bundlePath);
    private static native void nativeInstallCrashHandler(String crashPath);
    private static native void nativeDumpRingBuffer(String outPath);

    private TouchControlsView touchOverlay;

    boolean isEnglish() {
        return touchOverlay != null && touchOverlay.isEnglish();
    }

    private String tr(String ru, String en) {
        return isEnglish() ? en : ru;
    }
    private long createdAtMs = 0L;
    private boolean bridgeConfirmed = false;
    private boolean activeSkinRestored = false;
    private boolean virtualMouseInit = false;
    private float virtualMouseX = 0f;
    private float virtualMouseY = 0f;

    @Override
    protected String updateUnityCommandLineArguments(String cmdLine) {
        String base = super.updateUnityCommandLineArguments(cmdLine);
        if (base == null) base = "";
        try {
            SharedPreferences sp = getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE);
            int r = sp.getInt("gfx_renderer", 0);
            if (r == 1 && !base.contains("-force-vulkan")) {
                base = (base + " -force-vulkan").trim();
            } else if (r == 2 && !base.contains("-force-gles")) {
                base = (base + " -force-gles").trim();
            }
        } catch (Throwable ignored) { }
        return base;
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        createdAtMs = SystemClock.uptimeMillis();
        super.onCreate(savedInstanceState);
        installCrashHandlers();
        installUnityTouchScaler();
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
        if (!hasFocus && touchOverlay != null) {
            touchOverlay.releaseAll();
        }
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus && touchOverlay != null) {
            touchOverlay.reapplyDisplaySettings();
        }
    }

    private static boolean isPhysicalGamepadSource(int src) {
        return (src & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
            || (src & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event != null && touchOverlay != null && event.getDeviceId() > 0 && isPhysicalGamepadSource(event.getSource())) {
            int kc = event.getKeyCode();
            if (kc != KeyEvent.KEYCODE_VOLUME_UP && kc != KeyEvent.KEYCODE_VOLUME_DOWN
                    && kc != KeyEvent.KEYCODE_VOLUME_MUTE && kc != KeyEvent.KEYCODE_POWER) {
                touchOverlay.onPhysicalGamepadInput();
            }
        }
        return super.dispatchKeyEvent(event);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (event != null && touchOverlay != null && event.getDeviceId() > 0 && isPhysicalGamepadSource(event.getSource())) {
            float m = Math.max(
                Math.max(Math.abs(event.getAxisValue(MotionEvent.AXIS_X)), Math.abs(event.getAxisValue(MotionEvent.AXIS_Y))),
                Math.max(Math.abs(event.getAxisValue(MotionEvent.AXIS_Z)), Math.abs(event.getAxisValue(MotionEvent.AXIS_RZ)))
            );
            m = Math.max(m, Math.max(
                Math.max(Math.abs(event.getAxisValue(MotionEvent.AXIS_HAT_X)), Math.abs(event.getAxisValue(MotionEvent.AXIS_HAT_Y))),
                Math.max(Math.abs(event.getAxisValue(MotionEvent.AXIS_LTRIGGER)), Math.abs(event.getAxisValue(MotionEvent.AXIS_RTRIGGER)))
            ));
            if (m > 0.25f) {
                touchOverlay.onPhysicalGamepadInput();
            }
        }
        return super.dispatchGenericMotionEvent(event);
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (event != null && touchOverlay != null
                && event.getActionMasked() == MotionEvent.ACTION_DOWN
                && (event.getSource() & InputDevice.SOURCE_TOUCHSCREEN) == InputDevice.SOURCE_TOUCHSCREEN) {
            touchOverlay.onScreenTouchInput(event.getX(), event.getY());
        }
        return super.dispatchTouchEvent(event);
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
            Toast.makeText(this, tr("Сейвы ещё не созданы (папка SaveData пуста)", "No saves created yet (SaveData folder is empty)"), Toast.LENGTH_LONG).show();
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
            Toast.makeText(this, tr("Не удалось открыть выбор файла: ", "Failed to open file picker: ") + t.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    void launchSaveImport() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        try {
            startActivityForResult(intent, REQ_SAVE_IMPORT);
        } catch (Throwable t) {
            Toast.makeText(this, tr("Не удалось открыть выбор файла: ", "Failed to open file picker: ") + t.getMessage(), Toast.LENGTH_LONG).show();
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
        if (requestCode == REQ_MOD_IMPORT) {
            if (resultCode == RESULT_OK && data != null) {
                handleModImportIntent(data);
            }
            return;
        }
        if (requestCode == REQ_MUSIC_IMPORT) {
            if (resultCode == RESULT_OK && data != null) {
                handleMusicImportIntent(data);
            }
            return;
        }
        if (requestCode == REQ_SKIN_IMPORT) {
            if (resultCode == RESULT_OK && data != null) {
                handleSkinImportIntent(data);
            }
            return;
        }
        if (requestCode == REQ_DIAG_EXPORT) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                handleDiagExport(data.getData());
            }
            return;
        }
        super.onActivityResult(requestCode, resultCode, data);
    }

    private void handleSaveExport(Uri uri) {
        List<File> files = listSaveFiles();
        if (files.isEmpty()) {
            Toast.makeText(this, tr("Нет файлов для экспорта", "No files to export"), Toast.LENGTH_SHORT).show();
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
            Toast.makeText(this, tr("Экспортировано файлов: ", "Exported files: ") + count, Toast.LENGTH_LONG).show();
        } catch (Throwable t) {
            Toast.makeText(this, tr("Ошибка экспорта: ", "Export failed: ") + t.getMessage(), Toast.LENGTH_LONG).show();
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
            Toast.makeText(this, tr("Ошибка импорта: ", "Import failed: ") + t.getMessage(), Toast.LENGTH_LONG).show();
            return;
        }

        if (imported == 0) {
            new M3Ui.M3DialogBuilder(this)
                .setTitle(tr("Сейвы не найдены", "No Saves Found"))
                .setMessage(tr("В выбранном файле нет .brp / .brps / .bra / .brss / .brs файлов Bomb Rush Cyberfunk.", "No Bomb Rush Cyberfunk .brp / .brps / .bra / .brss / .brs files found in selection."))
                .setPositiveButton(tr("ОК", "OK"), null)
                .show();
            return;
        }

        new M3Ui.M3DialogBuilder(this)
            .setTitle(tr("Импорт завершён (" + imported + " файл.)", "Import complete (" + imported + " file(s))"))
            .setMessage(tr("Загружены: " + names.toString() + "\n\nПерезапустить игру сейчас, чтобы автосейв при выходе не перезаписал новый прогресс?", "Loaded: " + names.toString() + "\n\nRestart the game now so auto-save on exit will not overwrite your new progress?"))
            .setCancelable(false)
            .setPositiveButton(tr("Перезапустить", "Restart"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    restartGame();
                }
            })
            .setNegativeButton(tr("Позже", "Later"), null)
            .show();
    }

    void restartGame() {
        stopDiagRecording(false);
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

    private ViewGroup.LayoutParams origUnityLayoutParams = null;
    private boolean displayModeCustomized = false;
    private boolean unityTouchScalerInstalled = false;
    private int unityRenderW = 0;
    private int unityRenderH = 0;
    private final Matrix unityTouchMatrix = new Matrix();
    private final int[] unityLocTmp = new int[2];
    private String lastTouchLogKey = "";
    private int touchLogCount = 0;

    private void installUnityTouchScaler() {
        if (mUnityPlayer == null || unityTouchScalerInstalled) return;
        unityTouchScalerInstalled = true;
        mUnityPlayer.setOnTouchListener(new View.OnTouchListener() {
            @Override
            public boolean onTouch(View v, MotionEvent event) {
                return dispatchScaledEventToUnity(event, false);
            }
        });
    }

    private boolean dispatchScaledEventToUnity(MotionEvent event, boolean fromActivity) {
        if (mUnityPlayer == null || event == null) return false;
        SurfaceView sv = findSurfaceView(mUnityPlayer);
        int vw = (sv != null && sv.getWidth() > 0) ? sv.getWidth() : mUnityPlayer.getWidth();
        int vh = (sv != null && sv.getHeight() > 0) ? sv.getHeight() : mUnityPlayer.getHeight();
        int bw = 0, bh = 0;
        if (sv != null) {
            SurfaceHolder holder = sv.getHolder();
            if (holder != null) {
                Rect sf = holder.getSurfaceFrame();
                if (sf != null && sf.width() > 0 && sf.height() > 0) {
                    bw = sf.width();
                    bh = sf.height();
                }
            }
        }
        if (bw <= 0 || bh <= 0) {
            bw = unityRenderW;
            bh = unityRenderH;
        }
        if (vw <= 0 || vh <= 0 || bw <= 0 || bh <= 0) return false;
        if (Math.abs(bw - vw) <= 1 && Math.abs(bh - vh) <= 1) return false;
        float sx = (float) bw / (float) vw;
        float sy = (float) bh / (float) vh;
        if (sx < 0.1f || sx > 4.0f || sy < 0.1f || sy > 4.0f) return false;
        MotionEvent copy = MotionEvent.obtain(event);
        try {
            if (fromActivity) {
                mUnityPlayer.getLocationInWindow(unityLocTmp);
                unityTouchMatrix.setTranslate(-unityLocTmp[0], -unityLocTmp[1]);
                unityTouchMatrix.postScale(sx, sy);
            } else {
                unityTouchMatrix.setScale(sx, sy);
            }
            copy.transform(unityTouchMatrix);
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                String key = vw + "x" + vh + "->" + bw + "x" + bh;
                if (!key.equals(lastTouchLogKey)) {
                    lastTouchLogKey = key;
                    touchLogCount = 0;
                }
                if (touchLogCount < 3) {
                    touchLogCount++;
                    diagLog("TOUCH_SCALE", key
                        + " in=" + Math.round(event.getX()) + "," + Math.round(event.getY())
                        + " out=" + Math.round(copy.getX()) + "," + Math.round(copy.getY())
                        + " act=" + fromActivity);
                }
            }
            mUnityPlayer.injectEvent(copy);
            return true;
        } catch (Throwable ignored) {
            return false;
        } finally {
            copy.recycle();
        }
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        if (event != null && dispatchScaledEventToUnity(event, true)) {
            return true;
        }
        return super.onTouchEvent(event);
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        if (event != null && (event.getSource() & InputDevice.SOURCE_CLASS_POINTER) != 0
                && dispatchScaledEventToUnity(event, true)) {
            return true;
        }
        return super.onGenericMotionEvent(event);
    }

    void applyDisplayMode(int screenW, int screenH, int aspectIdx, int scalePct, boolean stretch) {
        try {
            if (mUnityPlayer == null || screenW <= 0 || screenH <= 0) return;
            installUnityTouchScaler();
            if (origUnityLayoutParams == null) {
                ViewGroup.LayoutParams curLp = mUnityPlayer.getLayoutParams();
                if (curLp != null) {
                    origUnityLayoutParams = (curLp instanceof FrameLayout.LayoutParams)
                        ? new FrameLayout.LayoutParams((FrameLayout.LayoutParams) curLp)
                        : new ViewGroup.LayoutParams(curLp);
                }
            }
            boolean isDefault = (aspectIdx == 0 && scalePct >= 100 && !stretch);
            if (isDefault && !displayModeCustomized) return;

            ViewParent parent = mUnityPlayer.getParent();
            if (parent instanceof View) {
                ((View) parent).setBackgroundColor(0xFF000000);
            }

            int[] dims = computeDisplayDims(screenW, screenH, aspectIdx, scalePct);
            int boxW = dims[0], boxH = dims[1], renderW = dims[2], renderH = dims[3];

            if (isDefault) {
                if (origUnityLayoutParams != null) {
                    mUnityPlayer.setLayoutParams(origUnityLayoutParams);
                } else {
                    mUnityPlayer.setLayoutParams(new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        Gravity.CENTER
                    ));
                }
                displayModeCustomized = false;
            } else {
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
                displayModeCustomized = true;
            }
            mUnityPlayer.requestLayout();

            SurfaceView sv = findSurfaceView(mUnityPlayer);
            int svW = 0, svH = 0;
            if (sv != null) {
                svW = sv.getWidth();
                svH = sv.getHeight();
                SurfaceHolder holder = sv.getHolder();
                if (holder != null) {
                    if (isDefault || (aspectIdx == 0 && scalePct >= 100)) {
                        holder.setSizeFromLayout();
                        unityRenderW = 0;
                        unityRenderH = 0;
                    } else {
                        holder.setFixedSize(renderW, renderH);
                        unityRenderW = renderW;
                        unityRenderH = renderH;
                    }
                    lastTouchLogKey = "";
                }
                sv.requestLayout();
            }
            View decor = (getWindow() != null) ? getWindow().getDecorView() : null;
            if (decor != null && Build.VERSION.SDK_INT >= 20) {
                decor.requestApplyInsets();
            }
            if (nativeLoaded) {
                if (isDefault || (aspectIdx == 0 && scalePct >= 100)) {
                    nativeSetRenderResolution(0, 0);
                } else {
                    nativeSetRenderResolution(renderW, renderH);
                }
            }
            diagLog("DISP", "apply screen=" + screenW + "x" + screenH
                + " unity=" + mUnityPlayer.getWidth() + "x" + mUnityPlayer.getHeight()
                + " sv=" + svW + "x" + svH
                + " aspect=" + aspectIdx + " scale=" + scalePct + " stretch=" + stretch
                + " render=" + renderW + "x" + renderH + " isDef=" + isDefault);
        } catch (Throwable ignored) { }
    }

    void applyDisplayRefreshRate(final int targetFps) {
        runOnUiThread(new Runnable() {
            @Override public void run() {
                try {
                    android.view.Window w = getWindow();
                    if (w == null) return;
                    if (android.os.Build.VERSION.SDK_INT >= 23) {
                        android.view.WindowManager.LayoutParams lp = w.getAttributes();
                        int wantModeId = 0;
                        float targetHz = (targetFps < 0) ? 240f : (float) targetFps;
                        if (targetFps != 0) {
                            android.view.Display disp = getWindowManager().getDefaultDisplay();
                            if (disp != null) {
                                android.view.Display.Mode cur = disp.getMode();
                                android.view.Display.Mode[] modes = disp.getSupportedModes();
                                int cw = cur != null ? cur.getPhysicalWidth() : 0;
                                int ch = cur != null ? cur.getPhysicalHeight() : 0;
                                float bestScore = -1e9f;
                                for (android.view.Display.Mode m : modes) {
                                    if (cw > 0 && (m.getPhysicalWidth() != cw || m.getPhysicalHeight() != ch)) continue;
                                    float hz = m.getRefreshRate();
                                    float score = (targetFps < 0)
                                        ? hz
                                        : (hz >= targetHz - 0.5f ? (1000f - Math.abs(hz - targetHz)) : hz);
                                    if (score > bestScore) {
                                        bestScore = score;
                                        wantModeId = m.getModeId();
                                    }
                                }
                            }
                        }
                        if (lp.preferredDisplayModeId != wantModeId) {
                            lp.preferredDisplayModeId = wantModeId;
                            w.setAttributes(lp);
                        }
                    }
                    if (android.os.Build.VERSION.SDK_INT >= 30 && mUnityPlayer != null) {
                        SurfaceView sv = findSurfaceView(mUnityPlayer);
                        if (sv != null && sv.getHolder() != null && sv.getHolder().getSurface() != null) {
                            android.view.Surface surf = sv.getHolder().getSurface();
                            if (surf.isValid()) {
                                float hz = (targetFps > 0) ? (float) targetFps : 0f;
                                java.lang.reflect.Method m = android.view.Surface.class.getMethod("setFrameRate", float.class, int.class);
                                m.invoke(surf, hz, 0);
                            }
                        }
                    }
                } catch (Throwable ignored) { }
            }
        });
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

    void setVirtualButton(int actionId, boolean down) {
        if (!isBridgeReady()) return;
        try {
            nativeSetVirtualButton(actionId, down);
        } catch (Throwable ignored) { }
    }

    void clearVirtualButtons() {
        if (!isBridgeReady()) return;
        try { nativeClearVirtualButtons(); } catch (Throwable ignored) { }
    }

    int getUiState() {
        if (!nativeLoaded) return UI_STATE_UNKNOWN;
        try { return nativeGetUiState(); } catch (Throwable ignored) { return UI_STATE_UNKNOWN; }
    }

    void setPlayerLook(int characterId, int outfitId, int moveStyleId) {
        if (characterId >= 0) {
            String boundPath = "";
            for (SkinItem si : listSkinItems()) {
                if (si.targetChar == characterId && si.file != null && si.file.isFile()) {
                    boundPath = si.file.getAbsolutePath();
                    break;
                }
            }
            setActiveSkinPath(boundPath);
            pushSkinTunerConfigToNative(boundPath);
        }
        if (!isBridgeReady()) return;
        try {
            nativeSetPlayerLook(characterId, outfitId, moveStyleId);
        } catch (Throwable ignored) { }
    }

    String getActiveSkinPath() {
        try {
            return getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE).getString("active_skin_path", "");
        } catch (Throwable ignored) {
            return "";
        }
    }

    void setActiveSkinPath(String path) {
        try {
            getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE)
                .edit().putString("active_skin_path", path == null ? "" : path).apply();
        } catch (Throwable ignored) { }
    }

    boolean isSkinApplyDefaultStyle() {
        try {
            return getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE).getBoolean("skin_apply_default_style", true);
        } catch (Throwable ignored) {
            return true;
        }
    }

    void setSkinApplyDefaultStyle(boolean val) {
        try {
            getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE)
                .edit().putBoolean("skin_apply_default_style", val).apply();
        } catch (Throwable ignored) { }
    }

    boolean isHideBoostVfx() {
        try {
            return getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE).getBoolean("skin_hide_boost_vfx", false);
        } catch (Throwable ignored) {
            return false;
        }
    }

    void setHideBoostVfx(boolean val) {
        try {
            getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE)
                .edit().putBoolean("skin_hide_boost_vfx", val).apply();
        } catch (Throwable ignored) { }
        pushBoostVfxConfigToNative(getActiveSkinPath());
    }

    boolean isHideBoostBurst() {
        try {
            return getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE).getBoolean("skin_hide_boost_burst", false);
        } catch (Throwable ignored) {
            return false;
        }
    }

    void setHideBoostBurst(boolean val) {
        try {
            getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE)
                .edit().putBoolean("skin_hide_boost_burst", val).apply();
        } catch (Throwable ignored) { }
        pushBoostVfxConfigToNative(getActiveSkinPath());
    }

    private String boostPrefSuffix(String skinPath) {
        if (skinPath == null || skinPath.isEmpty()) return "default";
        return String.valueOf(skinPath.hashCode());
    }

    float getSkinBoostOffsetY(String skinPath) {
        try {
            return getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE)
                .getFloat("skin_boost_y_" + boostPrefSuffix(skinPath), 0f);
        } catch (Throwable ignored) {
            return 0f;
        }
    }

    float getSkinBoostOffsetZ(String skinPath) {
        try {
            return getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE)
                .getFloat("skin_boost_z_" + boostPrefSuffix(skinPath), 0f);
        } catch (Throwable ignored) {
            return 0f;
        }
    }

    void setSkinBoostOffsets(String skinPath, float offY, float offZ) {
        try {
            String suf = boostPrefSuffix(skinPath);
            getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE).edit()
                .putFloat("skin_boost_y_" + suf, offY)
                .putFloat("skin_boost_z_" + suf, offZ)
                .apply();
        } catch (Throwable ignored) { }
        pushBoostVfxConfigToNative(skinPath);
    }

    void pushBoostVfxConfigToNative(String skinPath) {
        if (!nativeLoaded) return;
        try {
            int flags = (isHideBoostVfx() ? 1 : 0) | (isHideBoostBurst() ? 2 : 0);
            nativeSetBoostVfxConfig(flags, getSkinBoostOffsetY(skinPath), getSkinBoostOffsetZ(skinPath));
        } catch (Throwable ignored) { }
    }

    static final class SkinTunerData {
        static final int OBJ_COUNT = 6;
        static final int OBJ_MODEL = 0;
        static final int OBJ_BOARD = 1;
        static final int OBJ_BMX = 2;
        static final int OBJ_SKATE_L = 3;
        static final int OBJ_SKATE_R = 4;
        static final int OBJ_BOOST = 5;

        final float[][] pos = new float[OBJ_COUNT][3];
        final float[][] rot = new float[OBJ_COUNT][3];
        final float[] scale = new float[] { 1f, 1f, 1f, 1f, 1f, 1f };
        boolean mirror = true;

        void resetObj(int idx) {
            if (idx < 0 || idx >= OBJ_COUNT) return;
            pos[idx][0] = 0f; pos[idx][1] = 0f; pos[idx][2] = 0f;
            rot[idx][0] = 0f; rot[idx][1] = 0f; rot[idx][2] = 0f;
            scale[idx] = 1f;
        }
        void resetAll() {
            for (int i = 0; i < OBJ_COUNT; i++) resetObj(i);
        }
        void syncRightFromLeftMirrored() {
            pos[OBJ_SKATE_R][0] = -pos[OBJ_SKATE_L][0];
            pos[OBJ_SKATE_R][1] = pos[OBJ_SKATE_L][1];
            pos[OBJ_SKATE_R][2] = pos[OBJ_SKATE_L][2];
            rot[OBJ_SKATE_R][0] = rot[OBJ_SKATE_L][0];
            rot[OBJ_SKATE_R][1] = -rot[OBJ_SKATE_L][1];
            rot[OBJ_SKATE_R][2] = -rot[OBJ_SKATE_L][2];
            scale[OBJ_SKATE_R] = scale[OBJ_SKATE_L];
        }
        void syncLeftFromRightMirrored() {
            pos[OBJ_SKATE_L][0] = -pos[OBJ_SKATE_R][0];
            pos[OBJ_SKATE_L][1] = pos[OBJ_SKATE_R][1];
            pos[OBJ_SKATE_L][2] = pos[OBJ_SKATE_R][2];
            rot[OBJ_SKATE_L][0] = rot[OBJ_SKATE_R][0];
            rot[OBJ_SKATE_L][1] = -rot[OBJ_SKATE_R][1];
            rot[OBJ_SKATE_L][2] = -rot[OBJ_SKATE_R][2];
            scale[OBJ_SKATE_L] = scale[OBJ_SKATE_R];
        }
        float[] pack() {
            float[] out = new float[OBJ_COUNT * 7];
            for (int i = 0; i < OBJ_COUNT; i++) {
                int b = i * 7;
                out[b + 0] = pos[i][0]; out[b + 1] = pos[i][1]; out[b + 2] = pos[i][2];
                out[b + 3] = rot[i][0]; out[b + 4] = rot[i][1]; out[b + 5] = rot[i][2];
                out[b + 6] = scale[i];
            }
            return out;
        }
    }

    SkinTunerData getSkinTunerData(String skinPath) {
        SkinTunerData d = new SkinTunerData();
        if (skinPath == null || skinPath.isEmpty()) return d;
        try {
            String raw = getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE)
                .getString("skin_tuner_" + boostPrefSuffix(skinPath), "");
            if (raw != null && !raw.isEmpty()) {
                JSONObject o = new JSONObject(raw);
                d.mirror = o.optBoolean("mir", true);
                JSONArray arr = o.optJSONArray("objs");
                if (arr != null && arr.length() >= SkinTunerData.OBJ_COUNT) {
                    for (int i = 0; i < SkinTunerData.OBJ_COUNT; i++) {
                        JSONArray a = arr.optJSONArray(i);
                        if (a != null && a.length() >= 7) {
                            d.pos[i][0] = (float) a.optDouble(0, 0.0);
                            d.pos[i][1] = (float) a.optDouble(1, 0.0);
                            d.pos[i][2] = (float) a.optDouble(2, 0.0);
                            d.rot[i][0] = (float) a.optDouble(3, 0.0);
                            d.rot[i][1] = (float) a.optDouble(4, 0.0);
                            d.rot[i][2] = (float) a.optDouble(5, 0.0);
                            d.scale[i] = (float) a.optDouble(6, 1.0);
                        }
                    }
                } else {
                    // Legacy v1 migration
                    d.pos[0][1] = (float) o.optDouble("ry", 0.0);
                    d.pos[0][2] = (float) o.optDouble("rz", 0.0);
                    d.scale[0] = (float) o.optDouble("rs", 1.0);
                    d.rot[0][1] = (float) o.optDouble("rw", 0.0);
                    d.pos[3][0] = (float) o.optDouble("lpx", 0.0);
                    d.pos[3][1] = (float) o.optDouble("lpy", 0.0);
                    d.pos[3][2] = (float) o.optDouble("lpz", 0.0);
                    d.rot[3][0] = (float) o.optDouble("lrx", 0.0);
                    d.rot[3][1] = (float) o.optDouble("lry", 0.0);
                    d.rot[3][2] = (float) o.optDouble("lrz", 0.0);
                    d.scale[3] = (float) o.optDouble("lsc", 1.0);
                    d.pos[4][0] = (float) o.optDouble("rpx", 0.0);
                    d.pos[4][1] = (float) o.optDouble("rpy", 0.0);
                    d.pos[4][2] = (float) o.optDouble("rpz", 0.0);
                    d.rot[4][0] = (float) o.optDouble("rrx", 0.0);
                    d.rot[4][1] = (float) o.optDouble("rry", 0.0);
                    d.rot[4][2] = (float) o.optDouble("rrz", 0.0);
                    d.scale[4] = (float) o.optDouble("rsc", 1.0);
                }
            }
        } catch (Throwable ignored) { }
        return d;
    }

    void saveSkinTunerData(String skinPath, SkinTunerData d) {
        if (skinPath == null || skinPath.isEmpty() || d == null) return;
        try {
            JSONObject o = new JSONObject();
            o.put("mir", d.mirror);
            JSONArray arr = new JSONArray();
            for (int i = 0; i < SkinTunerData.OBJ_COUNT; i++) {
                JSONArray a = new JSONArray();
                a.put(d.pos[i][0]); a.put(d.pos[i][1]); a.put(d.pos[i][2]);
                a.put(d.rot[i][0]); a.put(d.rot[i][1]); a.put(d.rot[i][2]);
                a.put(d.scale[i]);
                arr.put(a);
            }
            o.put("objs", arr);
            getSharedPreferences("brc_touch_layout_v1", Context.MODE_PRIVATE).edit()
                .putString("skin_tuner_" + boostPrefSuffix(skinPath), o.toString()).apply();
        } catch (Throwable ignored) { }
        pushSkinTunerConfigToNative(skinPath);
    }

    void applySkinTunerLive(SkinTunerData d) {
        if (!nativeLoaded || d == null) return;
        try {
            nativeSetSkinTunerAll(d.pack());
        } catch (Throwable ignored) { }
    }

    void pushSkinTunerConfigToNative(String skinPath) {
        if (!nativeLoaded) return;
        try {
            SkinTunerData d = getSkinTunerData(skinPath);
            nativeSetSkinTunerAll(d.pack());
        } catch (Throwable ignored) { }
    }

    void setTunerGizmoActive(boolean active, int selectedObj) {
        if (!nativeLoaded) return;
        try {
            nativeSetTunerGizmoActive(active, selectedObj);
        } catch (Throwable ignored) { }
    }

    boolean getTunerAnchors(float[] outArr) {
        if (!nativeLoaded || outArr == null || outArr.length < 27) return false;
        try {
            return nativeGetTunerAnchors(outArr);
        } catch (Throwable ignored) {
            return false;
        }
    }

    void setSkinTunerStyle(int moveStyleId) {
        if (!isBridgeReady()) return;
        try {
            nativeSetPlayerLook(-1, -1, moveStyleId);
        } catch (Throwable ignored) { }
    }

    static int mapCrewBoomCharName(String name) {
        if (name == null) return -1;
        String k = name.trim().toLowerCase(Locale.US).replaceAll("[^a-z0-9]", "");
        if (k.isEmpty() || k.equals("none") || k.equals("null")) return -1;
        if (k.equals("girl1") || k.equals("vinyl")) return 0;
        if (k.equals("frank")) return 1;
        if (k.equals("ringdude") || k.equals("coil")) return 2;
        if (k.equals("metalhead") || k.equals("red")) return 3;
        if (k.equals("blockguy") || k.equals("tryce")) return 4;
        if (k.equals("spacegirl") || k.equals("bel")) return 5;
        if (k.equals("angel") || k.equals("rave") || k.equals("rietveld")) return 6;
        if (k.equals("eightball") || k.equals("mesh")) return 7;
        if (k.equals("dummy")) return 8;
        if (k.equals("dj") || k.equals("djcyber")) return 9;
        if (k.equals("medusa") || k.equals("eclipse") || k.equals("eclipsemember")) return 10;
        if (k.equals("boarder") || k.equals("dotexe") || k.equals("dotexemember") || k.equals("deviltheorymember")) return 11;
        if (k.equals("headman") || k.equals("faux") || k.equals("fauxwithboostpack")) return 12;
        if (k.equals("prince") || k.equals("fleshprince")) return 13;
        if (k.equals("jetpackbossplayer") || k.equals("jetpackboss") || k.equals("irene")) return 14;
        if (k.equals("legendface") || k.equals("felix")) return 15;
        if (k.equals("oldheadplayer") || k.equals("oldhead") || k.equals("oldheadmember")) return 16;
        if (k.equals("robot") || k.equals("base")) return 17;
        if (k.equals("skate") || k.equals("jay") || k.equals("jet")) return 18;
        if (k.equals("widekid") || k.equals("solace")) return 19;
        if (k.equals("futuregirl") || k.equals("futurism") || k.equals("futurismmember")) return 20;
        if (k.equals("puffergirl") || k.equals("rise")) return 21;
        if (k.equals("bungirl") || k.equals("shine")) return 22;
        if (k.equals("headmannojetpack") || k.equals("fauxwithoutboostpack")) return 23;
        if (k.equals("eightballboss") || k.equals("dotexeboss")) return 24;
        if (k.equals("legendmetalhead") || k.equals("legendred") || k.equals("redfelix") || k.equals("felixwithcyberhead")) return 25;
        return -1;
    }
    int getSkinDiag() {
        if (!nativeLoaded) return 0;
        try { return nativeGetSkinDiag(); } catch (Throwable ignored) { return 0; }
    }
    String getSkinError() {
        if (!nativeLoaded) return "";
        try { String r = nativeGetSkinError(); return r != null ? r : ""; } catch (Throwable ignored) { return ""; }
    }
    void applySkinFile(File f, String prefabName, String meshName, String texName, String activeRends, int outfitId) {
        if (f == null || !f.isFile() || !isBridgeReady()) return;
        try {
            nativeApplySkinFileEx(
                f.getAbsolutePath(),
                prefabName == null ? "" : prefabName,
                meshName == null ? "" : meshName,
                texName == null ? "" : texName,
                activeRends == null ? "" : activeRends,
                outfitId
            );
        } catch (Throwable ignored) { }
    }
    void applySkinFile(File f, String prefabName, String meshName, String texName, String activeRends) {
        applySkinFile(f, prefabName, meshName, texName, activeRends, 0);
    }
    void syncBoundSkinsToNative() {
        if (!isBridgeReady()) return;
        try {
            nativeClearBoundSkins();
            List<SkinItem> items = listSkinItems();
            String savedPath = getActiveSkinPath();
            SkinItem savedItem = null;
            for (SkinItem si : items) {
                if (si.file != null && si.file.getAbsolutePath().equals(savedPath)) {
                    savedItem = si;
                }
                if (si.targetChar >= 0 && si.targetChar < 26 && si.file != null && si.file.isFile()) {
                    nativeSetBoundSkinEx(
                        si.targetChar,
                        si.file.getAbsolutePath(),
                        si.prefabName == null ? "" : si.prefabName,
                        si.meshName == null ? "" : si.meshName,
                        si.texName == null ? "" : si.texName,
                        si.activeRends == null ? "" : si.activeRends,
                        si.selectedOutfit
                    );
                }
            }
            if (savedItem != null && savedItem.targetChar >= 0 && savedItem.targetChar < 26 && savedItem.file != null && savedItem.file.isFile()) {
                nativeSetBoundSkinEx(
                    savedItem.targetChar,
                    savedItem.file.getAbsolutePath(),
                    savedItem.prefabName == null ? "" : savedItem.prefabName,
                    savedItem.meshName == null ? "" : savedItem.meshName,
                    savedItem.texName == null ? "" : savedItem.texName,
                    savedItem.activeRends == null ? "" : savedItem.activeRends,
                    savedItem.selectedOutfit
                );
            }
            if (!activeSkinRestored) {
                activeSkinRestored = true;
                if (savedItem != null) {
                    activateSkinItem(savedItem, savedItem.selectedOutfit, isSkinApplyDefaultStyle());
                } else {
                    pushBoostVfxConfigToNative(savedPath);
                    pushSkinTunerConfigToNative(savedPath);
                }
            }
        } catch (Throwable ignored) { }
    }
    void activateSkinItem(SkinItem si, int outfitIdx, boolean applyDefaultStyle) {
        if (si == null || si.file == null || !si.file.isFile()) return;
        int oi = Math.max(0, Math.min(3, outfitIdx));
        si.selectedOutfit = oi;
        saveOutfitToManifest(si, oi);
        setActiveSkinPath(si.file.getAbsolutePath());
        diagLog("SKIN_UI", "activate label=" + si.label + " path=" + si.file.getAbsolutePath() + " sz=" + si.file.length() + " char=" + si.targetChar + " outfit=" + oi + " style=" + applyDefaultStyle + " pf=" + si.prefabName + " ready=" + isBridgeReady());
        if (!isBridgeReady()) return;
        pushBoostVfxConfigToNative(si.file.getAbsolutePath());
        pushSkinTunerConfigToNative(si.file.getAbsolutePath());
        try {
            int ms = (applyDefaultStyle && si.defaultMovestyle >= 0 && si.defaultMovestyle <= 4) ? si.defaultMovestyle : -1;
            if (si.targetChar >= 0 && si.targetChar < 26) {
                nativeSetBoundSkinEx(
                    si.targetChar,
                    si.file.getAbsolutePath(),
                    si.prefabName == null ? "" : si.prefabName,
                    si.meshName == null ? "" : si.meshName,
                    si.texName == null ? "" : si.texName,
                    si.activeRends == null ? "" : si.activeRends,
                    oi
                );
                nativeSetPlayerLook(si.targetChar, oi, ms);
            } else if (ms >= 0) {
                nativeSetPlayerLook(-1, oi, ms);
            }
            nativeApplySkinFileEx(
                si.file.getAbsolutePath(),
                si.prefabName == null ? "" : si.prefabName,
                si.meshName == null ? "" : si.meshName,
                si.texName == null ? "" : si.texName,
                si.activeRends == null ? "" : si.activeRends,
                oi
            );
        } catch (Throwable ignored) { }
    }
    void activateSkinItem(SkinItem si) {
        if (si == null) return;
        activateSkinItem(si, si.selectedOutfit, isSkinApplyDefaultStyle());
    }

    void clearCustomSkin() {
        setActiveSkinPath("");
        pushSkinTunerConfigToNative("");
        diagLog("SKIN_UI", "clearCustomSkin");
        if (!isBridgeReady()) return;
        try {
            nativeClearSkin();
        } catch (Throwable ignored) { }
    }

    void applyModConfig(float fov, boolean infBoost, float speedMult, float jumpMult, boolean noPolice) {
        if (!nativeLoaded) return;
        try {
            nativeSetModConfig(fov, infBoost ? 1 : 0, speedMult, jumpMult, noPolice ? 1 : 0);
        } catch (Throwable ignored) { }
    }

    void applyGraphicsConfig(int targetFps, int vsync, int msaa, int shadows, int shadowRes,
            int shadowCascades, float shadowDist, float lodBias, int aniso, int maxQueued,
            int postProcess, int dynBones, float farClip) {
        if (!nativeLoaded) return;
        try {
            nativeSetGraphicsConfig(targetFps, vsync, msaa, shadows, shadowRes, shadowCascades,
                shadowDist, lodBias, aniso, maxQueued, postProcess, dynBones, farClip);
        } catch (Throwable ignored) { }
    }

    String getGraphicsInfo() {
        if (!nativeLoaded) return "";
        try {
            String s = nativeGetGraphicsInfo();
            return s != null ? s : "";
        } catch (Throwable ignored) {
            return "";
        }
    }

    void queueCustomMusicFile(File f, boolean playNow) {
        if (f == null || !f.isFile() || !isBridgeReady()) return;
        String lower = f.getName().toLowerCase(Locale.US);
        int audioType = 13; // MPEG (.mp3)
        if (lower.endsWith(".ogg")) audioType = 14;
        else if (lower.endsWith(".wav")) audioType = 20;
        String title = f.getName();
        int dot = title.lastIndexOf('.');
        if (dot > 0) title = title.substring(0, dot);
        try {
            nativeQueueCustomMusic(Uri.fromFile(f).toString(), title, audioType, playNow);
        } catch (Throwable ignored) { }
    }

    void skipMusicTrack() {
        if (!nativeLoaded) return;
        try {
            nativeNextMusicTrack();
        } catch (Throwable ignored) { }
    }

    void prevMusicTrack() {
        if (!nativeLoaded) return;
        try {
            nativePrevMusicTrack();
        } catch (Throwable ignored) { }
    }

    void playAllCustomMusic(List<File> files, boolean clearStock) {
        if (!isBridgeReady() || files == null || files.isEmpty()) return;
        try {
            if (clearStock) nativeClearMusicTracks();
            for (int i = 0; i < files.size(); i++) {
                queueCustomMusicFile(files.get(i), i == 0);
            }
        } catch (Throwable ignored) { }
    }

    String getCurrentMusicTitle() {
        if (!nativeLoaded) return "";
        try {
            String t = nativeGetCurrentMusicTitle();
            return t != null ? t : "";
        } catch (Throwable ignored) {
            return "";
        }
    }

    static class ModEntry {
        String id;
        String name;
        String type; // "bundle" or "so"
        boolean enabled;
        List<String> files = new ArrayList<>();
    }

    File resolvePersistentRoot() {
        if (isBridgeReady()) {
            try {
                String p = nativeGetPersistentDataPath();
                if (p != null && !p.isEmpty()) return new File(p);
            } catch (Throwable ignored) { }
        }
        File extRoot = getExternalFilesDir(null);
        if (extRoot != null) {
            File extAssets = new File(extRoot, "Assets");
            File extSave = new File(extRoot, "SaveData");
            if (extAssets.isDirectory() || extSave.isDirectory()) return extRoot;
        }
        File intRoot = getFilesDir();
        if (new File(intRoot, "Assets").isDirectory()) return intRoot;
        return extRoot != null ? extRoot : intRoot;
    }

    private File getModsRoot() {
        File d = new File(resolvePersistentRoot(), "Mods");
        if (!d.exists()) d.mkdirs();
        return d;
    }

    private File getCustomMusicDir() {
        File d = new File(getModsRoot(), "music");
        if (!d.exists()) d.mkdirs();
        return d;
    }

    private File getModBackupsDir() {
        File d = new File(getModsRoot(), "backups");
        if (!d.exists()) d.mkdirs();
        return d;
    }

    private File getModPacksDir() {
        File d = new File(getModsRoot(), "packs");
        if (!d.exists()) d.mkdirs();
        return d;
    }

    // --- Blackbox Diagnostic Recorder (logcat + native IL2CPP + CBB + UI events) ---
    private final Object diagLock = new Object();
    private volatile boolean diagRecording = false;
    private File diagLogFile = null;
    private File lastDiagLogFile = null;
    private java.lang.Process diagLogcatProc = null;
    private Thread diagLogcatThread = null;
    private OutputStreamWriter diagFallbackWriter = null;

    private static boolean crashHandlerInstalled = false;

    File getDiagLogsDir() {
        File d = new File(getModsRoot(), "logs");
        if (!d.exists()) d.mkdirs();
        return d;
    }

    private File getPendingCrashFile() {
        return new File(getDiagLogsDir(), "brc-crash-last.log");
    }

    private boolean saveFileToDownloads(File src, String displayName) {
        if (src == null || !src.isFile() || src.length() <= 0L) return false;
        if (Build.VERSION.SDK_INT >= 29) {
            Uri inserted = null;
            try {
                ContentValues cv = new ContentValues();
                cv.put(MediaStore.MediaColumns.DISPLAY_NAME, displayName);
                cv.put(MediaStore.MediaColumns.MIME_TYPE, "text/plain");
                cv.put(MediaStore.MediaColumns.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS);
                cv.put(MediaStore.MediaColumns.IS_PENDING, 1);
                inserted = getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, cv);
                if (inserted != null) {
                    try (InputStream is = new FileInputStream(src);
                         OutputStream os = getContentResolver().openOutputStream(inserted)) {
                        if (os == null) throw new RuntimeException("os null");
                        byte[] buf = new byte[16384];
                        int n;
                        while ((n = is.read(buf)) > 0) os.write(buf, 0, n);
                        os.flush();
                    }
                    cv.clear();
                    cv.put(MediaStore.MediaColumns.IS_PENDING, 0);
                    getContentResolver().update(inserted, cv, null, null);
                    return true;
                }
            } catch (Throwable ignored) {
                if (inserted != null) {
                    try { getContentResolver().delete(inserted, null, null); } catch (Throwable ignored2) { }
                }
            }
        }
        try {
            File dl = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS);
            if (!dl.exists()) dl.mkdirs();
            File dst = new File(dl, displayName);
            try (InputStream is = new FileInputStream(src);
                 OutputStream os = new FileOutputStream(dst)) {
                byte[] buf = new byte[16384];
                int n;
                while ((n = is.read(buf)) > 0) os.write(buf, 0, n);
                os.flush();
            }
            return true;
        } catch (Throwable ignored) {
            return false;
        }
    }

    private void installCrashHandlers() {
        final File pending = getPendingCrashFile();
        if (pending.isFile() && pending.length() > 0L) {
            String ts = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date(pending.lastModified() > 0L ? pending.lastModified() : System.currentTimeMillis()));
            final String outName = "brc-crash-" + ts + ".log";
            File archived = new File(getDiagLogsDir(), outName);
            boolean savedDl = saveFileToDownloads(pending, outName);
            if (savedDl) {
                try {
                    if (archived.exists()) archived.delete();
                    pending.renameTo(archived);
                    lastDiagLogFile = archived;
                } catch (Throwable ignored) {
                    lastDiagLogFile = pending;
                }
                final String msg = tr("Лог вылета сохранён в Download: ", "Crash log saved to Download: ") + outName;
                runOnUiThread(new Runnable() {
                    @Override public void run() {
                        try { Toast.makeText(BrcTouchActivity.this, msg, Toast.LENGTH_LONG).show(); } catch (Throwable ignored) { }
                    }
                });
            } else {
                lastDiagLogFile = pending;
            }
        }
        if (nativeLoaded) {
            try { nativeInstallCrashHandler(pending.getAbsolutePath()); } catch (Throwable ignored) { }
        }
        if (crashHandlerInstalled) return;
        crashHandlerInstalled = true;
        final Thread.UncaughtExceptionHandler prev = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler(new Thread.UncaughtExceptionHandler() {
            @Override public void uncaughtException(Thread t, Throwable e) {
                try {
                    String ts = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date());
                    String outName = "brc-crash-" + ts + ".log";
                    File f = getPendingCrashFile();
                    StringWriter sw = new StringWriter();
                    PrintWriter pw = new PrintWriter(sw);
                    pw.println("=== BRC JAVA CRASH ===");
                    pw.println("thread=" + (t != null ? t.getName() : "?"));
                    pw.println("device=" + Build.MANUFACTURER + " " + Build.MODEL + " android=" + Build.VERSION.RELEASE + " sdk=" + Build.VERSION.SDK_INT);
                    pw.println("activeSkin=" + getActiveSkinPath());
                    pw.println("skinDiag=" + getSkinDiag() + " skinErr=" + getSkinError());
                    if (e != null) e.printStackTrace(pw);
                    pw.flush();
                    try (OutputStreamWriter w = new OutputStreamWriter(new FileOutputStream(f, false), "UTF-8")) {
                        w.write(sw.toString());
                        w.flush();
                    }
                    if (nativeLoaded) {
                        try { nativeDumpRingBuffer(f.getAbsolutePath()); } catch (Throwable ignored2) { }
                    }
                    saveFileToDownloads(f, outName);
                } catch (Throwable ignored) { }
                if (prev != null) prev.uncaughtException(t, e);
            }
        });
    }

    boolean isDiagRecording() { return diagRecording; }

    File getLastDiagLogFile() {
        return (diagRecording && diagLogFile != null) ? diagLogFile : lastDiagLogFile;
    }

    void diagLog(String tag, String msg) {
        if (nativeLoaded) {
            try {
                nativeLogDiagEvent(tag == null ? "UI" : tag, msg == null ? "" : msg);
                return;
            } catch (Throwable ignored) { }
        }
        synchronized (diagLock) {
            if (diagFallbackWriter != null) {
                try {
                    String ts = new SimpleDateFormat("HH:mm:ss.SSS", Locale.US).format(new Date());
                    diagFallbackWriter.write("[" + ts + "] [" + (tag == null ? "UI" : tag) + "] " + (msg == null ? "" : msg) + "\n");
                    diagFallbackWriter.flush();
                } catch (Throwable ignored) { }
            }
        }
    }

    void toggleDiagRecording() {
        if (diagRecording) stopDiagRecording(true);
        else startDiagRecording();
        if (touchOverlay != null) touchOverlay.invalidate();
    }

    void startDiagRecording() {
        synchronized (diagLock) {
            if (diagRecording) return;
            String ts = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date());
            File f = new File(getDiagLogsDir(), "brc-diag-" + ts + ".log");
            diagLogFile = f;
            lastDiagLogFile = f;
            diagRecording = true;
            if (nativeLoaded) {
                try { nativeSetDiagRecording(true, f.getAbsolutePath()); }
                catch (Throwable t) { nativeLoadError = String.valueOf(t); }
            } else {
                try { diagFallbackWriter = new OutputStreamWriter(new FileOutputStream(f, true), "UTF-8"); }
                catch (Throwable ignored) { }
            }
        }
        final int pid = Process.myPid();
        diagLog("SYS", "device=" + Build.MANUFACTURER + " " + Build.MODEL
            + " android=" + Build.VERSION.RELEASE + " sdk=" + Build.VERSION.SDK_INT
            + " pid=" + pid + " nativeLoaded=" + nativeLoaded
            + " nativeErr=" + (nativeLoadError == null ? "" : nativeLoadError)
            + " bridgeReady=" + isBridgeReady()
            + " activeSkin=" + getActiveSkinPath());
        try {
            List<SkinItem> sk = listSkinItems();
            diagLog("SYS", "skinsCount=" + sk.size() + " skinDiag=" + getSkinDiag() + " skinErr=" + getSkinError());
            for (int i = 0; i < sk.size() && i < 20; i++) {
                SkinItem s = sk.get(i);
                diagLog("SKIN_LIST", "#" + i + " label=" + s.label
                    + " file=" + (s.file != null ? s.file.getAbsolutePath() : "null")
                    + " sz=" + (s.file != null ? s.file.length() : -1)
                    + " targetChar=" + s.targetChar + " outfit=" + s.selectedOutfit
                    + " pf=" + s.prefabName + " ver=" + s.manifestVer);
            }
        } catch (Throwable t) {
            diagLog("SYS", "skin list err=" + t.getMessage());
        }
        final Thread t = new Thread(new Runnable() {
            @Override public void run() {
                try {
                    java.lang.Process dump = Runtime.getRuntime().exec(new String[] { "logcat", "-d", "-v", "threadtime", "--pid=" + pid });
                    BufferedReader br = new BufferedReader(new InputStreamReader(dump.getInputStream()));
                    ArrayList<String> tail = new ArrayList<>();
                    String line;
                    while ((line = br.readLine()) != null) {
                        tail.add(line);
                        if (tail.size() > 220) tail.remove(0);
                    }
                    br.close();
                    dump.destroy();
                    for (int i = 0; i < tail.size() && diagRecording; i++) diagLog("LOGCAT_PRE", tail.get(i));
                } catch (Throwable ignored) { }

                String[][] cmds = new String[][] {
                    new String[] { "logcat", "-v", "threadtime", "--pid=" + pid },
                    new String[] { "logcat", "-v", "threadtime", "-s", "Unity:V", "brcoverlay:V", "AndroidRuntime:V", "DEBUG:V", "CRASHDUMP:V" }
                };
                for (int ci = 0; ci < cmds.length && diagRecording; ci++) {
                    java.lang.Process p = null;
                    int readCount = 0;
                    try {
                        p = Runtime.getRuntime().exec(cmds[ci]);
                        synchronized (diagLock) {
                            if (!diagRecording) { p.destroy(); return; }
                            diagLogcatProc = p;
                        }
                        BufferedReader br = new BufferedReader(new InputStreamReader(p.getInputStream()));
                        String line;
                        while (diagRecording && (line = br.readLine()) != null) {
                            readCount++;
                            diagLog("LOGCAT", line);
                        }
                        br.close();
                    } catch (Throwable ex) {
                        if (diagRecording) diagLog("REC", "logcat err: " + ex.getMessage());
                    } finally {
                        if (p != null) { try { p.destroy(); } catch (Throwable ignored) { } }
                        synchronized (diagLock) { if (diagLogcatProc == p) diagLogcatProc = null; }
                    }
                    if (readCount > 0 || !diagRecording) break;
                }
            }
        }, "brc-diag-logcat");
        t.setDaemon(true);
        diagLogcatThread = t;
        t.start();
        Toast.makeText(this, tr("● Запись лога начата", "● Diagnostic recording started"), Toast.LENGTH_SHORT).show();
    }

    void stopDiagRecording(final boolean offerExport) {
        final File saved;
        java.lang.Process p;
        synchronized (diagLock) {
            if (!diagRecording) return;
            diagRecording = false;
            p = diagLogcatProc;
            diagLogcatProc = null;
            saved = diagLogFile;
        }
        if (p != null) { try { p.destroy(); } catch (Throwable ignored) { } }
        if (nativeLoaded) {
            try {
                diagLog("REC", "stopped by user; skinDiag=" + getSkinDiag() + " skinErr=" + getSkinError());
                nativeSetDiagRecording(false, null);
            } catch (Throwable ignored) { }
        }
        synchronized (diagLock) {
            if (diagFallbackWriter != null) {
                try { diagFallbackWriter.flush(); diagFallbackWriter.close(); } catch (Throwable ignored) { }
                diagFallbackWriter = null;
            }
        }
        if (offerExport && saved != null) {
            final long szKb = Math.max(1L, saved.length() / 1024L);
            runOnUiThread(new Runnable() {
                @Override public void run() {
                    if (touchOverlay != null) touchOverlay.invalidate();
                    new M3Ui.M3DialogBuilder(BrcTouchActivity.this)
                        .setTitle(tr("Запись лога остановлена", "Diagnostic Log Saved"))
                        .setMessage(tr(
                            "Файл записан (" + szKb + " КБ):\n" + saved.getAbsolutePath() + "\n\nСохранить копию в выбранную папку?",
                            "Saved (" + szKb + " KB):\n" + saved.getAbsolutePath() + "\n\nExport a copy to share?"
                        ))
                        .setPositiveButton(tr("Сохранить .log", "Export .log"), new DialogInterface.OnClickListener() {
                            @Override public void onClick(DialogInterface d, int w) { launchDiagExport(); }
                        })
                        .setNegativeButton(tr("Закрыть", "Close"), null)
                        .show();
                }
            });
        }
    }

    void launchDiagExport() {
        File f = getLastDiagLogFile();
        if (f == null || !f.isFile()) {
            Toast.makeText(this, tr("Лог ещё не записан. Нажмите REC для записи.", "No diagnostic log yet. Tap REC to record."), Toast.LENGTH_LONG).show();
            return;
        }
        Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("text/plain");
        intent.putExtra(Intent.EXTRA_TITLE, f.getName());
        try { startActivityForResult(intent, REQ_DIAG_EXPORT); }
        catch (Throwable t) { Toast.makeText(this, tr("Не удалось открыть сохранение: ", "Export picker failed: ") + t.getMessage(), Toast.LENGTH_LONG).show(); }
    }

    private void handleDiagExport(Uri uri) {
        File src = getLastDiagLogFile();
        if (src == null || !src.isFile()) {
            Toast.makeText(this, tr("Файл лога не найден", "Log file not found"), Toast.LENGTH_SHORT).show();
            return;
        }
        try (InputStream is = new FileInputStream(src); OutputStream os = getContentResolver().openOutputStream(uri)) {
            if (os == null) throw new RuntimeException("output stream null");
            byte[] buf = new byte[16384];
            int n;
            while ((n = is.read(buf)) > 0) os.write(buf, 0, n);
            os.flush();
            Toast.makeText(this, tr("Лог сохранён: ", "Log exported: ") + src.getName(), Toast.LENGTH_LONG).show();
        } catch (Throwable t) {
            Toast.makeText(this, tr("Ошибка сохранения лога: ", "Log export failed: ") + t.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    @Override
    protected void onDestroy() {
        stopDiagRecording(false);
        super.onDestroy();
    }

    private File getSkinsDir() {
        File d = new File(getModsRoot(), "skins");
        if (!d.exists()) d.mkdirs();
        return d;
    }

    static class SkinItem {
        String label;
        String characterName = "";
        String id = "";
        File file;
        File manifestFile;
        File packDir;
        String prefabName = "";
        String meshName = "";
        String texName = "";
        String activeRends = "";
        int targetChar = -1; // Standalone CrewBoom overlay slot by default
        int defaultMovestyle = -1;
        int selectedOutfit = 0;
        int outfitCount = 0;
        String[] outfitNames = new String[] { "Outfit 1", "Outfit 2", "Outfit 3", "Outfit 4" };
        String[] outfitActiveRends = new String[] { "", "", "", "" };
        int manifestVer = 0;
        int decodedTextures = 0;
        int unsupportedTextures = 0;
        @Override public String toString() { return label; }
    }
    List<SkinItem> listSkinItems() {
        List<SkinItem> out = new ArrayList<>();
        File root = getSkinsDir();
        scanSkinsDir(root, out);
        return out;
    }
    private void saveOutfitToManifest(SkinItem si, int outfitIdx) {
        if (si == null || si.manifestFile == null || !si.manifestFile.isFile()) return;
        try {
            JSONObject o = readJsonObj(si.manifestFile);
            if (o == null) o = new JSONObject();
            o.put("selectedOutfit", outfitIdx);
            writeJsonObj(si.manifestFile, o);
        } catch (Throwable ignored) { }
    }
    void setSkinOutfit(SkinItem si, int outfitIdx) {
        if (si == null) return;
        int oi = Math.max(0, Math.min(3, outfitIdx));
        si.selectedOutfit = oi;
        if (oi < si.outfitActiveRends.length && si.outfitActiveRends[oi] != null && !si.outfitActiveRends[oi].isEmpty()) {
            si.activeRends = si.outfitActiveRends[oi];
        }
        saveOutfitToManifest(si, oi);
        String active = getActiveSkinPath();
        if (si.file != null && si.file.getAbsolutePath().equals(active)) {
            if (isBridgeReady()) {
                try {
                    if (si.targetChar >= 0 && si.targetChar < 26) {
                        nativeSetBoundSkinEx(
                            si.targetChar,
                            si.file.getAbsolutePath(),
                            si.prefabName == null ? "" : si.prefabName,
                            si.meshName == null ? "" : si.meshName,
                            si.texName == null ? "" : si.texName,
                            si.activeRends == null ? "" : si.activeRends,
                            oi
                        );
                    }
                    nativeSetSkinOutfit(oi);
                    nativeSetPlayerLook(-1, oi, -1);
                } catch (Throwable ignored) { }
            }
        } else {
            activateSkinItem(si, oi, isSkinApplyDefaultStyle());
        }
    }
    void setSkinTargetChar(SkinItem si, int charId) {
        if (si == null) return;
        si.targetChar = charId;
        if (si.manifestFile != null && si.manifestFile.isFile()) {
            try {
                JSONObject o = readJsonObj(si.manifestFile);
                if (o == null) o = new JSONObject();
                o.put("targetChar", charId);
                writeJsonObj(si.manifestFile, o);
            } catch (Throwable ignored) { }
        }
        syncBoundSkinsToNative();
    }
    void deleteSkinItem(SkinItem si) {
        if (si == null) return;
        if (si.file != null && si.file.getAbsolutePath().equals(getActiveSkinPath())) {
            clearCustomSkin();
        }
        if (si.packDir != null && !si.packDir.equals(getSkinsDir())) {
            deleteRecursive(si.packDir);
        } else if (si.file != null && si.file.isFile()) {
            si.file.delete();
        }
        syncBoundSkinsToNative();
    }
    private static JSONObject readJsonObj(File f) {
        if (f == null || !f.isFile()) return null;
        try (FileInputStream fis = new FileInputStream(f)) {
            byte[] b = new byte[(int) Math.min(f.length(), 131072)];
            int n = fis.read(b);
            if (n > 0) return new JSONObject(new String(b, 0, n, "UTF-8"));
        } catch (Throwable ignored) { }
        return null;
    }
    private static void writeJsonObj(File f, JSONObject o) {
        if (f == null || o == null) return;
        try (FileOutputStream fos = new FileOutputStream(f)) {
            fos.write(o.toString(2).getBytes("UTF-8"));
        } catch (Throwable ignored) { }
    }
    private static boolean isSkinFile(String n) {
        if (n == null) return false;
        String l = n.toLowerCase(Locale.US);
        if (l.startsWith(".")) return false;
        return l.endsWith(".png") || l.endsWith(".jpg") || l.endsWith(".jpeg") || l.endsWith(".bundle");
    }
    private void scanSkinsDir(File dir, List<SkinItem> out) {
        File[] list = dir.listFiles();
        if (list == null) return;
        File mf = new File(dir, "skin_manifest.json");
        JSONObject mo = readJsonObj(mf);
        String manifestPrefab = mo != null ? mo.optString("primaryPrefab", "") : "";
        String manifestMesh = mo != null ? mo.optString("primaryMesh", "") : "";
        String manifestTex = mo != null ? mo.optString("primaryTexture", "") : "";
        String charName = mo != null ? mo.optString("characterName", mo.optString("name", "")) : "";
        String charId = mo != null ? mo.optString("id", "") : "";
        int targetChar = mo != null ? mo.optInt("targetChar", -1) : -1;
        int defaultMs = mo != null ? mo.optInt("defaultMovestyle", -1) : -1;
        int selOutfit = mo != null ? Math.max(0, Math.min(3, mo.optInt("selectedOutfit", 0))) : 0;
        int manVer = mo != null ? mo.optInt("manifestVer", 1) : 1;
        int decTex = mo != null ? mo.optInt("decodedTextures", 0) : 0;
        int unsupTex = mo != null ? mo.optInt("unsupportedTextures", 0) : 0;
        StringBuilder activeRends = new StringBuilder();
        String[] oNames = new String[] { "Outfit 1", "Outfit 2", "Outfit 3", "Outfit 4" };
        String[] oRends = new String[] { "", "", "", "" };
        int oCount = 0;
        if (mo != null) {
            JSONArray ar = mo.optJSONArray("activeRenderers");
            if (ar != null) {
                for (int i = 0; i < ar.length(); i++) {
                    String rn = ar.optString(i, "");
                    if (!rn.isEmpty()) {
                        if (activeRends.length() > 0) activeRends.append('|');
                        activeRends.append(rn);
                    }
                }
            }
            JSONArray oa = mo.optJSONArray("outfits");
            if (oa != null) {
                oCount = Math.min(4, oa.length());
                for (int i = 0; i < oCount; i++) {
                    JSONObject oo = oa.optJSONObject(i);
                    if (oo == null) continue;
                    String onm = oo.optString("name", "");
                    if (!onm.isEmpty()) oNames[i] = onm;
                    JSONArray er = oo.optJSONArray("enabledRenderers");
                    if (er != null) {
                        StringBuilder osb = new StringBuilder();
                        for (int j = 0; j < er.length(); j++) {
                            String rn = er.optString(j, "");
                            if (!rn.isEmpty()) {
                                if (osb.length() > 0) osb.append('|');
                                osb.append(rn);
                            }
                        }
                        oRends[i] = osb.toString();
                    }
                }
            }
        }
        boolean hasBundle = false;
        for (File f : list) {
            if (f.isFile() && f.getName().toLowerCase(Locale.US).endsWith(".bundle")) {
                hasBundle = true;
                break;
            }
        }
        for (File f : list) {
            if (f.isDirectory()) {
                scanSkinsDir(f, out);
            } else if (f.isFile() && isSkinFile(f.getName())) {
                boolean isB = f.getName().toLowerCase(Locale.US).endsWith(".bundle");
                if (hasBundle && !isB) {
                    // Clean up legacy loose .png dumps inside a CrewBoom .bundle folder
                    f.delete();
                    continue;
                }
                SkinItem it = new SkinItem();
                it.file = f;
                it.packDir = dir;
                it.manifestFile = mf.isFile() ? mf : null;
                it.characterName = charName;
                it.id = charId;
                it.targetChar = targetChar;
                it.defaultMovestyle = defaultMs;
                it.selectedOutfit = selOutfit;
                it.outfitCount = oCount;
                it.outfitNames = oNames;
                it.outfitActiveRends = oRends;
                it.manifestVer = manVer;
                it.decodedTextures = decTex;
                it.unsupportedTextures = unsupTex;
                it.activeRends = (selOutfit < 4 && !oRends[selOutfit].isEmpty()) ? oRends[selOutfit] : activeRends.toString();
                String rel = dir.equals(getSkinsDir()) ? f.getName() : (dir.getName() + "/" + f.getName());
                if (isB) {
                    String title = charName.isEmpty() ? rel : charName;
                    it.label = title;
                    it.prefabName = manifestPrefab;
                    it.meshName = manifestMesh;
                    it.texName = manifestTex;
                } else {
                    it.label = "[PNG] " + rel;
                }
                out.add(it);
            }
        }
    }

    private File getModRegistryFile() {
        return new File(getModsRoot(), "registry.json");
    }

    private File getPrivateSoDir() {
        return getDir("modlibs", MODE_PRIVATE);
    }

    List<File> listCustomMusicFiles() {
        List<File> out = new ArrayList<>();
        File dir = getCustomMusicDir();
        File[] list = dir.listFiles();
        if (list != null) {
            for (File f : list) {
                if (f.isFile() && isAudioFileName(f.getName())) out.add(f);
            }
        }
        return out;
    }

    private static boolean isAudioFileName(String name) {
        if (name == null) return false;
        String l = name.toLowerCase(Locale.US);
        if (l.startsWith(".")) return false;
        return l.endsWith(".mp3") || l.endsWith(".ogg") || l.endsWith(".wav");
    }

    List<ModEntry> loadModRegistry() {
        List<ModEntry> out = new ArrayList<>();
        File reg = getModRegistryFile();
        if (!reg.isFile()) return out;
        try (FileInputStream fis = new FileInputStream(reg)) {
            byte[] buf = new byte[(int) Math.min(reg.length(), 1024 * 1024)];
            int n = fis.read(buf);
            if (n <= 0) return out;
            JSONArray arr = new JSONArray(new String(buf, 0, n, "UTF-8"));
            for (int i = 0; i < arr.length(); i++) {
                JSONObject o = arr.getJSONObject(i);
                ModEntry e = new ModEntry();
                e.id = o.getString("id");
                e.name = o.getString("name");
                e.type = o.optString("type", "bundle");
                e.enabled = o.optBoolean("enabled", true);
                JSONArray fa = o.optJSONArray("files");
                if (fa != null) {
                    for (int j = 0; j < fa.length(); j++) e.files.add(fa.getString(j));
                }
                out.add(e);
            }
        } catch (Throwable ignored) { }
        return out;
    }

    private void saveModRegistry(List<ModEntry> list) {
        try {
            JSONArray arr = new JSONArray();
            for (ModEntry e : list) {
                JSONObject o = new JSONObject();
                o.put("id", e.id);
                o.put("name", e.name);
                o.put("type", e.type);
                o.put("enabled", e.enabled);
                JSONArray fa = new JSONArray();
                for (String s : e.files) fa.put(s);
                o.put("files", fa);
                arr.put(o);
            }
            try (FileOutputStream fos = new FileOutputStream(getModRegistryFile())) {
                fos.write(arr.toString(2).getBytes("UTF-8"));
            }
        } catch (Throwable ignored) { }
    }

    private static void copyFileRaw(File src, File dst) throws Exception {
        File parent = dst.getParentFile();
        if (parent != null && !parent.exists()) parent.mkdirs();
        File tmp = new File(parent, dst.getName() + ".tmp");
        try (FileInputStream fis = new FileInputStream(src);
             FileOutputStream fos = new FileOutputStream(tmp)) {
            byte[] buf = new byte[32768];
            int n;
            while ((n = fis.read(buf)) > 0) fos.write(buf, 0, n);
            fos.getFD().sync();
        }
        if (dst.exists()) dst.delete();
        if (!tmp.renameTo(dst)) {
            try (FileInputStream fis = new FileInputStream(tmp);
                 FileOutputStream fos = new FileOutputStream(dst)) {
                byte[] buf = new byte[32768];
                int n;
                while ((n = fis.read(buf)) > 0) fos.write(buf, 0, n);
            }
            tmp.delete();
        }
    }

    private static void deleteRecursive(File f) {
        if (f == null || !f.exists()) return;
        if (f.isDirectory()) {
            File[] children = f.listFiles();
            if (children != null) {
                for (File c : children) deleteRecursive(c);
            }
        }
        f.delete();
    }

    private static boolean hasUnityFsMagic(File f) {
        if (f == null || !f.isFile() || f.length() < 8) return false;
        try (FileInputStream fis = new FileInputStream(f)) {
            byte[] h = new byte[7];
            if (fis.read(h) != 7) return false;
            return h[0] == 'U' && h[1] == 'n' && h[2] == 'i' && h[3] == 't'
                && h[4] == 'y' && h[5] == 'F' && h[6] == 'S';
        } catch (Throwable t) {
            return false;
        }
    }

    private void syncExternalShaderSentinel(File assetsDir) {
        File sentinel = new File(assetsDir, ".use_external_shaders");
        List<ModEntry> list = loadModRegistry();
        boolean needSentinel = false;
        for (ModEntry m : list) {
            if (m.enabled && m.files.contains("common_game_shaders")) {
                needSentinel = true;
                break;
            }
        }
        try {
            if (needSentinel && !sentinel.exists()) {
                try (FileOutputStream fos = new FileOutputStream(sentinel)) { fos.write('1'); }
            } else if (!needSentinel && sentinel.exists()) {
                sentinel.delete();
            }
        } catch (Throwable ignored) { }
    }

    void setModEnabled(String modId, boolean enable) {
        List<ModEntry> list = loadModRegistry();
        ModEntry target = null;
        for (ModEntry m : list) {
            if (m.id.equals(modId)) { target = m; break; }
        }
        if (target == null || target.enabled == enable) return;

        File assetsDir = new File(resolvePersistentRoot(), "Assets");
        if (!assetsDir.exists()) assetsDir.mkdirs();
        File packDir = new File(getModPacksDir(), target.id);
        File backupsDir = getModBackupsDir();

        try {
            if ("so".equals(target.type)) {
                File soDir = getPrivateSoDir();
                for (String fn : target.files) {
                    File dst = new File(soDir, fn);
                    if (enable) {
                        File src = new File(packDir, fn);
                        if (src.isFile()) {
                            copyFileRaw(src, dst);
                            dst.setExecutable(true, false);
                            dst.setReadable(true, false);
                            if (isBridgeReady()) nativeLoadModLibrary(dst.getAbsolutePath());
                        }
                    } else {
                        if (dst.exists()) dst.delete();
                    }
                }
            } else {
                for (String fn : target.files) {
                    File live = new File(assetsDir, fn);
                    File backup = new File(backupsDir, fn);
                    if (enable) {
                        if (live.exists() && !backup.exists()) {
                            copyFileRaw(live, backup);
                        }
                        File src = new File(packDir, fn);
                        if (src.isFile()) copyFileRaw(src, live);
                    } else {
                        if (backup.isFile()) {
                            copyFileRaw(backup, live);
                        } else if (live.exists()) {
                            live.delete();
                        }
                    }
                }
                syncExternalShaderSentinel(assetsDir);
            }
            target.enabled = enable;
            saveModRegistry(list);
        } catch (Throwable t) {
            Toast.makeText(this, tr("Ошибка переключения мода: ", "Failed to toggle mod: ") + t.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    void deleteMod(String modId) {
        setModEnabled(modId, false);
        List<ModEntry> list = loadModRegistry();
        for (int i = 0; i < list.size(); i++) {
            if (list.get(i).id.equals(modId)) {
                list.remove(i);
                break;
            }
        }
        saveModRegistry(list);
        deleteRecursive(new File(getModPacksDir(), modId));
    }

    void autoLoadStartupPlugins() {
        if (!isBridgeReady()) return;
        List<ModEntry> list = loadModRegistry();
        File soDir = getPrivateSoDir();
        for (ModEntry m : list) {
            if (m.enabled && "so".equals(m.type)) {
                for (String fn : m.files) {
                    File f = new File(soDir, fn);
                    if (!f.isFile()) {
                        File src = new File(new File(getModPacksDir(), m.id), fn);
                        if (src.isFile()) {
                            try { copyFileRaw(src, f); } catch (Throwable ignored) { }
                        }
                    }
                    if (f.isFile()) {
                        f.setExecutable(true, false);
                        f.setReadable(true, false);
                        nativeLoadModLibrary(f.getAbsolutePath());
                    }
                }
            }
        }
    }

    void launchModImport() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        try {
            startActivityForResult(intent, REQ_MOD_IMPORT);
        } catch (Throwable t) {
            Toast.makeText(this, tr("Ошибка выбора мода: ", "Failed to pick mod: ") + t.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    void launchSkinImport() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        try {
            startActivityForResult(intent, REQ_SKIN_IMPORT);
        } catch (Throwable t) {
            Toast.makeText(this, tr("Ошибка выбора скина: ", "Failed to pick skin: ") + t.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    private void saveTargetCharToManifest(File packDir, String charToReplace) {
        if (packDir == null || charToReplace == null) return;
        File mf = new File(packDir, "skin_manifest.json");
        JSONObject o = readJsonObj(mf);
        if (o == null) return;
        int mapped = mapCrewBoomCharName(charToReplace);
        try {
            o.put("targetChar", -1);
            o.put("characterToReplace", charToReplace);
            writeJsonObj(mf, o);
        } catch (Throwable ignored) { }
    }
    private SkinItem buildSkinItemFromPackDir(File packDir) {
        List<SkinItem> tmp = new ArrayList<>();
        scanSkinsDir(packDir, tmp);
        for (SkinItem si : tmp) {
            if (si.file != null && si.file.getName().toLowerCase(Locale.US).endsWith(".bundle")) return si;
        }
        return tmp.isEmpty() ? null : tmp.get(0);
    }
    private void handleSkinImportIntent(Intent data) {
        final List<Uri> uris = extractUris(data);
        final File skinsDir = getSkinsDir();
        Toast.makeText(this, tr("Импорт и конвертация CrewBoom...", "Importing & converting CrewBoom..."), Toast.LENGTH_SHORT).show();
        new Thread(new Runnable() {
            @Override public void run() {
                int count = 0;
                SkinItem firstItem = null;
                final StringBuilder errLog = new StringBuilder();
                Map<String, String> looseJsonByStem = new HashMap<>();
                String looseFallbackChar = "None";
                for (Uri uri : uris) {
                    String jName = queryDisplayName(uri);
                    if (jName == null) continue;
                    String jBase = new File(jName).getName();
                    String jLow = jBase.toLowerCase(Locale.US);
                    if (jLow.endsWith(".json")) {
                        try (InputStream is = getContentResolver().openInputStream(uri)) {
                            ByteArrayOutputStream baos = new ByteArrayOutputStream();
                            byte[] buf = new byte[4096];
                            int nr;
                            while ((nr = is.read(buf)) > 0) baos.write(buf, 0, nr);
                            String jt = new String(baos.toByteArray(), "UTF-8");
                            String jStem = jLow.substring(0, jLow.length() - 5);
                            looseJsonByStem.put(jStem, jt);
                            JSONObject jo = new JSONObject(jt);
                            if (jo.has("CharacterToReplace") && "None".equals(looseFallbackChar)) {
                                looseFallbackChar = jo.optString("CharacterToReplace", "None");
                            }
                        } catch (Throwable ignored) { }
                    }
                }
                for (Uri uri : uris) {
                    String name = queryDisplayName(uri);
                    if (name == null || name.isEmpty()) continue;
                    String base = new File(name).getName();
                    String lower = base.toLowerCase(Locale.US);
                    try {
                        if (lower.endsWith(".zip")) {
                            String stem = base.substring(0, base.length() - 4).replaceAll("[^a-zA-Z0-9._-]", "_");
                            File zipStage = new File(skinsDir, "_tmp_" + System.currentTimeMillis());
                            zipStage.mkdirs();
                            List<File> cbbs = new ArrayList<>();
                            List<String> jsonTexts = new ArrayList<>();
                            Map<String, String> jsonByStem = new HashMap<>();
                            try (InputStream is = getContentResolver().openInputStream(uri);
                                 ZipInputStream zis = new ZipInputStream(is)) {
                                ZipEntry ze;
                                while ((ze = zis.getNextEntry()) != null) {
                                    if (ze.isDirectory()) { zis.closeEntry(); continue; }
                                    String bn = new File(ze.getName().replace('\\', '/')).getName();
                                    String bnl = bn.toLowerCase(Locale.US);
                                    if (bnl.endsWith(".cbb")) {
                                        File cf = new File(zipStage, bn);
                                        writeStreamAtomic(zis, cf);
                                        cbbs.add(cf);
                                    } else if (bnl.endsWith(".json")) {
                                        ByteArrayOutputStream baos = new ByteArrayOutputStream();
                                        byte[] buf = new byte[4096];
                                        int n;
                                        while ((n = zis.read(buf)) > 0) baos.write(buf, 0, n);
                                        String jt = new String(baos.toByteArray(), "UTF-8");
                                        jsonTexts.add(jt);
                                        String jStem = bnl.substring(0, bnl.length() - 5);
                                        jsonByStem.put(jStem, jt);
                                    }
                                    zis.closeEntry();
                                }
                            }
                            String fallbackChar = "None";
                            for (String jt : jsonTexts) {
                                try {
                                    JSONObject jo = new JSONObject(jt);
                                    if (jo.has("CharacterToReplace")) {
                                        fallbackChar = jo.optString("CharacterToReplace", "None");
                                        break;
                                    }
                                } catch (Throwable ignored) { }
                            }
                            for (File cf : cbbs) {
                                String cName = cf.getName();
                                String rawStem = cName.substring(0, cName.length() - 4).toLowerCase(Locale.US);
                                String cStem = cName.substring(0, cName.length() - 4).replaceAll("[^a-zA-Z0-9._-]", "_");
                                if (cStem.isEmpty()) cStem = stem;
                                String charToReplace = fallbackChar;
                                String matchedJson = jsonByStem.get(rawStem);
                                if (matchedJson != null) {
                                    try {
                                        JSONObject jo = new JSONObject(matchedJson);
                                        if (jo.has("CharacterToReplace")) {
                                            charToReplace = jo.optString("CharacterToReplace", "None");
                                        }
                                    } catch (Throwable ignored) { }
                                }
                                File packDir = new File(skinsDir, cStem);
                                packDir.mkdirs();
                                String err = nativeLoaded ? nativeConvertCbb(cf.getAbsolutePath(), packDir.getAbsolutePath()) : "native library not loaded";
                                diagLog("SKIN_UI", "convert zip cbb=" + cName + " err=" + (err == null ? "OK" : err));
                                if (err == null) {
                                    saveTargetCharToManifest(packDir, charToReplace);
                                    SkinItem si = buildSkinItemFromPackDir(packDir);
                                    if (si != null) {
                                        if (firstItem == null) firstItem = si;
                                        count++;
                                    }
                                } else {
                                    errLog.append(cName).append(": ").append(err).append("\n");
                                }
                            }
                            deleteRecursive(zipStage);
                        } else if (lower.endsWith(".cbb")) {
                            String stem = base.substring(0, base.length() - 4).replaceAll("[^a-zA-Z0-9._-]", "_");
                            File packDir = new File(skinsDir, stem);
                            packDir.mkdirs();
                            File tmpCbb = new File(packDir, base + ".in");
                            try (InputStream is = getContentResolver().openInputStream(uri)) {
                                writeStreamAtomic(is, tmpCbb);
                            }
                            String err = nativeLoaded ? nativeConvertCbb(tmpCbb.getAbsolutePath(), packDir.getAbsolutePath()) : "native library not loaded";
                            diagLog("SKIN_UI", "convert cbb=" + base + " err=" + (err == null ? "OK" : err));
                            tmpCbb.delete();
                            if (err == null) {
                                String rawStem = base.substring(0, base.length() - 4).toLowerCase(Locale.US);
                                String cReplace = looseFallbackChar;
                                String mj = looseJsonByStem.get(rawStem);
                                if (mj != null) {
                                    try {
                                        JSONObject jo = new JSONObject(mj);
                                        if (jo.has("CharacterToReplace")) cReplace = jo.optString("CharacterToReplace", cReplace);
                                    } catch (Throwable ignored) { }
                                }
                                saveTargetCharToManifest(packDir, cReplace);
                                SkinItem si = buildSkinItemFromPackDir(packDir);
                                if (si != null) {
                                    if (firstItem == null) firstItem = si;
                                    count++;
                                }
                            } else {
                                errLog.append(base).append(": ").append(err).append("\n");
                            }
                        } else if (isSkinFile(base)) {
                            File dst = new File(skinsDir, base);
                            try (InputStream is = getContentResolver().openInputStream(uri)) {
                                writeStreamAtomic(is, dst);
                                SkinItem si = new SkinItem();
                                si.file = dst;
                                si.label = "[PNG] " + base;
                                si.targetChar = -1;
                                if (firstItem == null) firstItem = si;
                                count++;
                            }
                        }
                    } catch (Throwable t) {
                        errLog.append(base).append(": ").append(t.getMessage()).append("\n");
                    }
                }
                final int fCount = count;
                final SkinItem fItem = firstItem;
                runOnUiThread(new Runnable() {
                    @Override public void run() {
                        syncBoundSkinsToNative();
                        if (fCount > 0) {
                            if (fItem != null) activateSkinItem(fItem);
                            Toast.makeText(BrcTouchActivity.this, tr("Импортировано скинов CrewBoom: ", "Imported CrewBoom skins: ") + fCount, Toast.LENGTH_LONG).show();
                        } else if (errLog.length() > 0) {
                            new M3Ui.M3DialogBuilder(BrcTouchActivity.this)
                                .setTitle(tr("Ошибка импорта скина", "Skin Import Error"))
                                .setMessage(errLog.toString())
                                .setPositiveButton(tr("ОК", "OK"), null)
                                .show();
                        } else {
                            Toast.makeText(BrcTouchActivity.this, tr("Скины (.cbb/.zip/.png/.jpg/.bundle) не найдены", "No skins (.cbb/.zip/.png/.jpg/.bundle) found"), Toast.LENGTH_SHORT).show();
                        }
                    }
                });
            }
        }).start();
    }
    void launchMusicImport() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        try {
            startActivityForResult(intent, REQ_MUSIC_IMPORT);
        } catch (Throwable t) {
            Toast.makeText(this, tr("Ошибка выбора музыки: ", "Failed to pick music: ") + t.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    private List<Uri> extractUris(Intent data) {
        List<Uri> uris = new ArrayList<>();
        ClipData cd = data.getClipData();
        if (cd != null) {
            for (int i = 0; i < cd.getItemCount(); i++) {
                Uri u = cd.getItemAt(i).getUri();
                if (u != null) uris.add(u);
            }
        } else if (data.getData() != null) {
            uris.add(data.getData());
        }
        return uris;
    }

    private void handleMusicImportIntent(Intent data) {
        List<Uri> uris = extractUris(data);
        File musicDir = getCustomMusicDir();
        int count = 0;
        for (Uri uri : uris) {
            String name = queryDisplayName(uri);
            if (name == null || name.isEmpty()) continue;
            String lower = name.toLowerCase(Locale.US);
            try {
                if (lower.endsWith(".zip")) {
                    try (InputStream is = getContentResolver().openInputStream(uri);
                         ZipInputStream zis = new ZipInputStream(is)) {
                        ZipEntry ze;
                        while ((ze = zis.getNextEntry()) != null) {
                            if (ze.isDirectory()) { zis.closeEntry(); continue; }
                            String bn = new File(ze.getName().replace('\\', '/')).getName();
                            if (isAudioFileName(bn)) {
                                File dst = new File(musicDir, bn);
                                writeStreamAtomic(zis, dst);
                                queueCustomMusicFile(dst, count == 0);
                                count++;
                            }
                            zis.closeEntry();
                        }
                    }
                } else if (isAudioFileName(name)) {
                    File dst = new File(musicDir, new File(name).getName());
                    try (InputStream is = getContentResolver().openInputStream(uri)) {
                        writeStreamAtomic(is, dst);
                        queueCustomMusicFile(dst, count == 0);
                        count++;
                    }
                }
            } catch (Throwable ignored) { }
        }
        if (count > 0) {
            Toast.makeText(this, tr("Импортировано треков: " + count + " (добавлены в плеер!)", "Imported tracks: " + count + " (added to player!)"), Toast.LENGTH_LONG).show();
        } else {
            Toast.makeText(this, tr("Аудиофайлы (.mp3/.ogg/.wav) не найдены", "No audio files (.mp3/.ogg/.wav) found"), Toast.LENGTH_SHORT).show();
        }
    }

    private void handleModImportIntent(Intent data) {
        List<Uri> uris = extractUris(data);
        int bundlesCount = 0;
        int soCount = 0;
        int musicCount = 0;
        StringBuilder errLog = new StringBuilder();
        File assetsDir = new File(resolvePersistentRoot(), "Assets");
        if (!assetsDir.exists()) assetsDir.mkdirs();

        int modSeq = 0;
        for (Uri uri : uris) {
            modSeq++;
            String name = queryDisplayName(uri);
            if (name == null || name.isEmpty()) name = "mod_" + System.currentTimeMillis() + "_" + modSeq;
            String safeBase = new File(name).getName();
            String lower = safeBase.toLowerCase(Locale.US);

            if (lower.endsWith(".zip")) {
                String modId = "mod_" + System.currentTimeMillis() + "_" + modSeq;
                File packDir = new File(getModPacksDir(), modId);
                packDir.mkdirs();
                ModEntry bundleEntry = new ModEntry();
                bundleEntry.id = modId;
                bundleEntry.name = safeBase.substring(0, safeBase.length() - 4);
                bundleEntry.type = "bundle";
                bundleEntry.enabled = false;

                String soId = modId + "_so";
                File soPackDir = new File(getModPacksDir(), soId);
                ModEntry soEntry = new ModEntry();
                soEntry.id = soId;
                soEntry.name = bundleEntry.name + " (Plugin .so)";
                soEntry.type = "so";
                soEntry.enabled = false;

                try (InputStream is = getContentResolver().openInputStream(uri);
                     ZipInputStream zis = new ZipInputStream(is)) {
                    ZipEntry ze;
                    while ((ze = zis.getNextEntry()) != null) {
                        if (ze.isDirectory()) { zis.closeEntry(); continue; }
                        String ep = ze.getName().replace('\\', '/');
                        if (ep.contains("__MACOSX") || ep.endsWith(".meta")) { zis.closeEntry(); continue; }
                        String bn = new File(ep).getName();
                        String bnl = bn.toLowerCase(Locale.US);
                        if (isAudioFileName(bn)) {
                            File mDst = new File(getCustomMusicDir(), bn);
                            writeStreamAtomic(zis, mDst);
                            queueCustomMusicFile(mDst, false);
                            musicCount++;
                        } else if (bnl.endsWith(".so")) {
                            if (!ep.contains("armeabi") && !ep.contains("x86")) {
                                soPackDir.mkdirs();
                                writeStreamAtomic(zis, new File(soPackDir, bn));
                                soEntry.files.add(bn);
                                soCount++;
                            }
                        } else if (!bnl.endsWith(".dll") && !bnl.endsWith(".txt")
                                && !bnl.endsWith(".json") && !bnl.endsWith(".md") && !bnl.endsWith(".png")) {
                            String outName = bn.endsWith(".bundle") ? bn.substring(0, bn.length() - 7) : bn;
                            File tmpF = new File(packDir, outName);
                            writeStreamAtomic(zis, tmpF);
                            if (hasUnityFsMagic(tmpF) || ep.contains("Assets/")) {
                                bundleEntry.files.add(outName);
                                bundlesCount++;
                            } else {
                                tmpF.delete();
                            }
                        }
                        zis.closeEntry();
                    }
                } catch (Throwable t) {
                    errLog.append(t.getMessage()).append("\n");
                }
                List<ModEntry> reg = loadModRegistry();
                if (!bundleEntry.files.isEmpty()) {
                    reg.add(bundleEntry);
                    saveModRegistry(reg);
                    setModEnabled(bundleEntry.id, true);
                } else {
                    deleteRecursive(packDir);
                }
                if (!soEntry.files.isEmpty()) {
                    reg = loadModRegistry();
                    reg.add(soEntry);
                    saveModRegistry(reg);
                    setModEnabled(soEntry.id, true);
                }
            } else if (lower.endsWith(".so")) {
                String modId = "so_" + System.currentTimeMillis() + "_" + modSeq;
                File packDir = new File(getModPacksDir(), modId);
                packDir.mkdirs();
                try (InputStream is = getContentResolver().openInputStream(uri)) {
                    writeStreamAtomic(is, new File(packDir, safeBase));
                    ModEntry e = new ModEntry();
                    e.id = modId;
                    e.name = safeBase;
                    e.type = "so";
                    e.enabled = false;
                    e.files.add(safeBase);
                    List<ModEntry> reg = loadModRegistry();
                    reg.add(e);
                    saveModRegistry(reg);
                    setModEnabled(e.id, true);
                    soCount++;
                } catch (Throwable t) {
                    errLog.append(t.getMessage()).append("\n");
                }
            } else if (isAudioFileName(safeBase)) {
                try (InputStream is = getContentResolver().openInputStream(uri)) {
                    File dst = new File(getCustomMusicDir(), safeBase);
                    writeStreamAtomic(is, dst);
                    queueCustomMusicFile(dst, true);
                    musicCount++;
                } catch (Throwable t) {
                    errLog.append(t.getMessage()).append("\n");
                }
            } else {
                String modId = "bnd_" + System.currentTimeMillis() + "_" + modSeq;
                String outName = safeBase.endsWith(".bundle") ? safeBase.substring(0, safeBase.length() - 7) : safeBase;
                File packDir = new File(getModPacksDir(), modId);
                packDir.mkdirs();
                File dst = new File(packDir, outName);
                try (InputStream is = getContentResolver().openInputStream(uri)) {
                    writeStreamAtomic(is, dst);
                    if (hasUnityFsMagic(dst)) {
                        ModEntry e = new ModEntry();
                        e.id = modId;
                        e.name = outName;
                        e.type = "bundle";
                        e.enabled = false;
                        e.files.add(outName);
                        List<ModEntry> reg = loadModRegistry();
                        reg.add(e);
                        saveModRegistry(reg);
                        setModEnabled(e.id, true);
                        bundlesCount++;
                    } else {
                        deleteRecursive(packDir);
                        errLog.append(safeBase).append(tr(": не является UnityFS бандлом\n", ": not a UnityFS bundle\n"));
                    }
                } catch (Throwable t) {
                    errLog.append(t.getMessage()).append("\n");
                }
            }
        }

        if (bundlesCount > 0) {
            new M3Ui.M3DialogBuilder(this)
                .setTitle(tr("Мод установлен", "Mod Installed"))
                .setMessage(tr(
                    "Активировано бандлов: " + bundlesCount
                        + (soCount > 0 ? (", .so: " + soCount) : "")
                        + (musicCount > 0 ? (", треков: " + musicCount) : "")
                        + "\n\nПерезапустить игру, чтобы движок загрузил новые файлы?",
                    "Bundles enabled: " + bundlesCount
                        + (soCount > 0 ? (", .so: " + soCount) : "")
                        + (musicCount > 0 ? (", tracks: " + musicCount) : "")
                        + "\n\nRestart the game so the engine loads the new files?"
                ))
                .setPositiveButton(tr("Перезапустить", "Restart"), new DialogInterface.OnClickListener() {
                    @Override public void onClick(DialogInterface d, int w) { restartGame(); }
                })
                .setNegativeButton(tr("Позже", "Later"), null)
                .show();
        } else if (soCount > 0 || musicCount > 0) {
            Toast.makeText(this, tr("Загружено (.so: " + soCount + ", треков: " + musicCount + ")", "Loaded (.so: " + soCount + ", tracks: " + musicCount + ")"), Toast.LENGTH_LONG).show();
        } else {
            new M3Ui.M3DialogBuilder(this)
                .setTitle(tr("Мод не распознан", "Unrecognized Mod"))
                .setMessage(tr("Поддерживаются: .zip (с бандлами/музыкой/.so), Android AssetBundle (UnityFS), .mp3/.ogg/.wav и .so плагины.\n", "Supported: .zip (bundles/music/.so), Android AssetBundle (UnityFS), .mp3/.ogg/.wav and .so plugins.\n") + errLog.toString())
                .setPositiveButton(tr("ОК", "OK"), null)
                .show();
        }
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

    long getUnityFpsPacked() {
        if (!nativeLoaded) return 0L;
        try {
            return nativeGetUnityFpsPacked();
        } catch (Throwable ignored) {
            return 0L;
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
            if (!dispatchScaledEventToUnity(ev, false)) {
                mUnityPlayer.injectEvent(ev);
            }
            ev.recycle();
        } catch (Throwable ignored) { }
    }
}
