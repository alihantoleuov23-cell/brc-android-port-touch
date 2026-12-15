package com.unity3d.player;

import android.content.Context;
import android.view.InputEvent;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.widget.FrameLayout;

public class UnityPlayer extends FrameLayout {
    public UnityPlayer(Context context) { super(context); }
    public boolean injectEvent(InputEvent event) { return false; }
    @Override public boolean onKeyDown(int keyCode, KeyEvent event) { return false; }
    @Override public boolean onKeyUp(int keyCode, KeyEvent event) { return false; }
    @Override public boolean onGenericMotionEvent(MotionEvent event) { return false; }
}
