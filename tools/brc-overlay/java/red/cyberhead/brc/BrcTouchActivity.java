package red.cyberhead.brc;

import android.os.Bundle;
import android.os.SystemClock;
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

import com.unity3d.player.UnityPlayerActivity;

public class BrcTouchActivity extends UnityPlayerActivity {
    public static final int AXIS_MENU_X = 0;
    public static final int AXIS_MENU_Y = 1;
    public static final int AXIS_MOVE_X = 5;
    public static final int AXIS_MOVE_Y = 6;
    public static final int AXIS_CAMERA_X = 13;
    public static final int AXIS_CAMERA_Y = 14;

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

    private TouchControlsView touchOverlay;
    private long createdAtMs = 0L;
    private boolean bridgeConfirmed = false;
    private float virtualMouseX = -1f;
    private float virtualMouseY = -1f;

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

    private void initVirtualMouse() {
        if (virtualMouseX < 0f && mUnityPlayer != null
                && mUnityPlayer.getWidth() > 0 && mUnityPlayer.getHeight() > 0) {
            virtualMouseX = mUnityPlayer.getWidth() * 0.5f;
            virtualMouseY = mUnityPlayer.getHeight() * 0.5f;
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
            pc.x = virtualMouseX >= 0f ? virtualMouseX : 500f;
            pc.y = virtualMouseY >= 0f ? virtualMouseY : 300f;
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
