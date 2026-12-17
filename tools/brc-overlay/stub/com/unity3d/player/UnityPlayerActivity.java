package com.unity3d.player;

import android.app.Activity;
import android.os.Bundle;

public class UnityPlayerActivity extends Activity {
    protected UnityPlayer mUnityPlayer;
    @Override protected void onCreate(Bundle savedInstanceState) { super.onCreate(savedInstanceState); }
    @Override protected void onPause() { super.onPause(); }
    @Override public void onWindowFocusChanged(boolean hasFocus) { super.onWindowFocusChanged(hasFocus); }
    protected String updateUnityCommandLineArguments(String cmdLine) { return cmdLine; }
}
