package red.cyberhead.brc;

import android.os.Bundle;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.ViewGroup;

import com.unity3d.player.UnityPlayerActivity;

public class BrcTouchActivity extends UnityPlayerActivity {
    public static final int AXIS_MOVE_X = 269356042;
    public static final int AXIS_MOVE_Y = 336596492;
    public static final int AXIS_CAMERA_X = 538844186;
    public static final int AXIS_CAMERA_Y = 572530204;
    public static final int AXIS_MENU_X = 100925952;
    public static final int AXIS_MENU_Y = 1510343682;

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
    private static native int nativeGetRenderedFrameCount();

    private TouchControlsView touchOverlay;
    private float virtualMouseX = -1f;
    private float virtualMouseY = -1f;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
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

    boolean isBridgeReady() {
        if (!nativeLoaded) return false;
        try {
            return nativeIsIl2CppReady();
        } catch (Throwable t) {
            return false;
        }
    }

    void setVirtualEnabled(boolean enabled) {
        if (!nativeLoaded) return;
        try {
            nativeSetVirtualEnabled(enabled);
        } catch (Throwable ignored) { }
    }

    void setVirtualAxis(int axisId, float value) {
        if (!nativeLoaded) return;
        try {
            nativeSetVirtualAxis(axisId, value);
        } catch (Throwable ignored) { }
    }

    int getGameFrameCount() {
        if (!nativeLoaded) return -1;
        try {
            return nativeGetRenderedFrameCount();
        } catch (Throwable t) {
            return -1;
        }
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
