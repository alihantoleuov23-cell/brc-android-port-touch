package red.cyberhead.brc;

import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.system.Os;
import android.system.OsConstants;
import java.io.BufferedReader;
import java.io.FileReader;
import android.os.Handler;
import android.os.Build;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.Looper;
import android.os.SystemClock;
import android.text.InputType;
import android.view.Choreographer;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.CompoundButton;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.Spinner;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

public class TouchControlsView extends View {
    private static final String PREFS_NAME = "brc_touch_layout_v1";
    private static final String KEY_LAYOUT = "layout_json";

    private static final int MODE_HYBRID = 0;   // 360 analog stick + mouse swipe camera
    private static final int MODE_GAMEPAD = 1;  // 360 analog stick + virtual right stick camera
    private static final int MODE_PC = 2;       // WASD + mouse swipe camera

    private static final int ASPECT_COUNT = 6;
    private static final int[] SCALE_VALUES = new int[] { 100, 85, 75, 60, 50, 35, 25 };

    private static class KeyOption {
        final String name;
        final String defaultLabel;
        final int keyCode;
        final int mouseBtn;
        final int vAction;

        KeyOption(String name, String defaultLabel, int keyCode, int mouseBtn, int vAction) {
            this.name = name;
            this.defaultLabel = defaultLabel;
            this.keyCode = keyCode;
            this.mouseBtn = mouseBtn;
            this.vAction = vAction;
        }

        @Override public String toString() { return name; }
    }

    private static final KeyOption[] KEY_OPTIONS = new KeyOption[] {
        new KeyOption("Space (Jump)", "JMP", KeyEvent.KEYCODE_SPACE, 0, BrcTouchActivity.BTN_JUMP),
        new KeyOption("Enter (OK)", "OK", KeyEvent.KEYCODE_ENTER, 0, BrcTouchActivity.BTN_MENU_CONFIRM),
        new KeyOption("Escape (Pause / Back)", "ESC", KeyEvent.KEYCODE_ESCAPE, 0, BrcTouchActivity.BTN_PAUSE),
        new KeyOption("Left Shift (Boost)", "BST", KeyEvent.KEYCODE_SHIFT_LEFT, 0, BrcTouchActivity.BTN_BOOST),
        new KeyOption("Left Ctrl (Slide / Manual)", "SLD", KeyEvent.KEYCODE_CTRL_LEFT, 0, BrcTouchActivity.BTN_SLIDE),
        new KeyOption("Tab", "TAB", KeyEvent.KEYCODE_TAB, 0, -1),
        new KeyOption("Left Alt", "ALT", KeyEvent.KEYCODE_ALT_LEFT, 0, -1),
        new KeyOption("Arrow Up", "\u25B2", KeyEvent.KEYCODE_DPAD_UP, 0, BrcTouchActivity.BTN_PHONE_UP),
        new KeyOption("Arrow Down", "\u25BC", KeyEvent.KEYCODE_DPAD_DOWN, 0, BrcTouchActivity.BTN_PHONE_DOWN),
        new KeyOption("Arrow Left", "\u25C0", KeyEvent.KEYCODE_DPAD_LEFT, 0, BrcTouchActivity.BTN_PHONE_LEFT),
        new KeyOption("Arrow Right", "\u25B6", KeyEvent.KEYCODE_DPAD_RIGHT, 0, BrcTouchActivity.BTN_PHONE_RIGHT),
        new KeyOption("E (Spray / Interact)", "SPR", KeyEvent.KEYCODE_E, 0, BrcTouchActivity.BTN_SPRAY),
        new KeyOption("Q (Switch Movestyle)", "BRD", KeyEvent.KEYCODE_Q, 0, BrcTouchActivity.BTN_STYLE),
        new KeyOption("F (Dance)", "DNC", KeyEvent.KEYCODE_F, 0, BrcTouchActivity.BTN_DANCE),
        new KeyOption("W", "W", KeyEvent.KEYCODE_W, 0, -1),
        new KeyOption("A", "A", KeyEvent.KEYCODE_A, 0, -1),
        new KeyOption("S", "S", KeyEvent.KEYCODE_S, 0, -1),
        new KeyOption("D", "D", KeyEvent.KEYCODE_D, 0, -1),
        new KeyOption("J / Trick 1 (Native)", "T1", KeyEvent.KEYCODE_J, 0, BrcTouchActivity.BTN_TRICK1),
        new KeyOption("K / Trick 2 (Native)", "T2", KeyEvent.KEYCODE_K, 0, BrcTouchActivity.BTN_TRICK2),
        new KeyOption("L / Trick 3 (Native)", "T3", KeyEvent.KEYCODE_L, 0, BrcTouchActivity.BTN_TRICK3),
        new KeyOption("Mouse Left (Click)", "M1", 0, MotionEvent.BUTTON_PRIMARY, -1),
        new KeyOption("Mouse Right", "M2", 0, MotionEvent.BUTTON_SECONDARY, -1),
        new KeyOption("Mouse Middle", "M3", 0, MotionEvent.BUTTON_TERTIARY, -1),
        new KeyOption("Mouse Button 4", "M4", 0, MotionEvent.BUTTON_BACK, -1),
        new KeyOption("R", "R", KeyEvent.KEYCODE_R, 0, -1),
        new KeyOption("C", "C", KeyEvent.KEYCODE_C, 0, -1),
        new KeyOption("V", "V", KeyEvent.KEYCODE_V, 0, -1),
        new KeyOption("Z", "Z", KeyEvent.KEYCODE_Z, 0, -1),
        new KeyOption("X", "X", KeyEvent.KEYCODE_X, 0, -1),
        new KeyOption("G", "G", KeyEvent.KEYCODE_G, 0, -1),
        new KeyOption("H", "H", KeyEvent.KEYCODE_H, 0, -1),
        new KeyOption("I", "I", KeyEvent.KEYCODE_I, 0, -1),
        new KeyOption("B", "B", KeyEvent.KEYCODE_B, 0, -1),
        new KeyOption("N", "N", KeyEvent.KEYCODE_N, 0, -1),
        new KeyOption("M", "M", KeyEvent.KEYCODE_M, 0, -1),
        new KeyOption("1", "1", KeyEvent.KEYCODE_1, 0, -1),
        new KeyOption("2", "2", KeyEvent.KEYCODE_2, 0, -1),
        new KeyOption("3", "3", KeyEvent.KEYCODE_3, 0, -1),
        new KeyOption("4", "4", KeyEvent.KEYCODE_4, 0, -1),
        new KeyOption("5", "5", KeyEvent.KEYCODE_5, 0, -1),
    };

    private static int inferVAction(int keyCode, String label) {
        if (keyCode == KeyEvent.KEYCODE_SPACE) return BrcTouchActivity.BTN_JUMP;
        if (keyCode == KeyEvent.KEYCODE_ENTER) return BrcTouchActivity.BTN_MENU_CONFIRM;
        if (keyCode == KeyEvent.KEYCODE_ESCAPE) return BrcTouchActivity.BTN_PAUSE;
        if (keyCode == KeyEvent.KEYCODE_SHIFT_LEFT) return BrcTouchActivity.BTN_BOOST;
        if (keyCode == KeyEvent.KEYCODE_CTRL_LEFT) return BrcTouchActivity.BTN_SLIDE;
        if (keyCode == KeyEvent.KEYCODE_DPAD_UP) return BrcTouchActivity.BTN_PHONE_UP;
        if (keyCode == KeyEvent.KEYCODE_DPAD_DOWN) return BrcTouchActivity.BTN_PHONE_DOWN;
        if (keyCode == KeyEvent.KEYCODE_DPAD_LEFT) return BrcTouchActivity.BTN_PHONE_LEFT;
        if (keyCode == KeyEvent.KEYCODE_DPAD_RIGHT) return BrcTouchActivity.BTN_PHONE_RIGHT;
        if (keyCode == KeyEvent.KEYCODE_E) return BrcTouchActivity.BTN_SPRAY;
        if (keyCode == KeyEvent.KEYCODE_Q) return BrcTouchActivity.BTN_STYLE;
        if (keyCode == KeyEvent.KEYCODE_F) return BrcTouchActivity.BTN_DANCE;
        if (keyCode == KeyEvent.KEYCODE_J || "T1".equalsIgnoreCase(label)) return BrcTouchActivity.BTN_TRICK1;
        if (keyCode == KeyEvent.KEYCODE_K || "T2".equalsIgnoreCase(label)) return BrcTouchActivity.BTN_TRICK2;
        if (keyCode == KeyEvent.KEYCODE_L || "T3".equalsIgnoreCase(label)) return BrcTouchActivity.BTN_TRICK3;
        return -1;
    }

    private static class Btn {
        String label;
        float nx, ny, scale;
        int keyCode;
        int mouseBtn;
        int vAction;
        int pid = -1;
        String hint;

        Btn(String label, float nx, float ny, float scale, int keyCode, int mouseBtn, int vAction) {
            this.label = label;
            this.nx = nx;
            this.ny = ny;
            this.scale = scale;
            this.keyCode = keyCode;
            this.mouseBtn = mouseBtn;
            this.vAction = vAction;
            updateHint();
        }
        void updateHint() {
            String k = null;
            if (keyCode == KeyEvent.KEYCODE_DPAD_UP || keyCode == KeyEvent.KEYCODE_DPAD_DOWN
                || keyCode == KeyEvent.KEYCODE_DPAD_LEFT || keyCode == KeyEvent.KEYCODE_DPAD_RIGHT) {
                k = null;
            } else if (keyCode == KeyEvent.KEYCODE_SPACE) k = "Space";
            else if (keyCode == KeyEvent.KEYCODE_ENTER) k = "Enter";
            else if (keyCode == KeyEvent.KEYCODE_ESCAPE) k = "Esc";
            else if (keyCode == KeyEvent.KEYCODE_SHIFT_LEFT || keyCode == KeyEvent.KEYCODE_SHIFT_RIGHT) k = "Shift";
            else if (keyCode == KeyEvent.KEYCODE_CTRL_LEFT || keyCode == KeyEvent.KEYCODE_CTRL_RIGHT) k = "Ctrl";
            else if (keyCode == KeyEvent.KEYCODE_ALT_LEFT || keyCode == KeyEvent.KEYCODE_ALT_RIGHT) k = "Alt";
            else if (keyCode == KeyEvent.KEYCODE_TAB) k = "Tab";
            else if (keyCode >= KeyEvent.KEYCODE_A && keyCode <= KeyEvent.KEYCODE_Z) k = String.valueOf((char) ('A' + keyCode - KeyEvent.KEYCODE_A));
            else if (keyCode >= KeyEvent.KEYCODE_0 && keyCode <= KeyEvent.KEYCODE_9) k = String.valueOf((char) ('0' + keyCode - KeyEvent.KEYCODE_0));
            else if (mouseBtn == MotionEvent.BUTTON_PRIMARY) k = "M1";
            else if (mouseBtn == MotionEvent.BUTTON_SECONDARY) k = "M2";
            else if (mouseBtn == MotionEvent.BUTTON_TERTIARY) k = "M3";
            else if (mouseBtn == MotionEvent.BUTTON_BACK) k = "M4";
            if (k != null && label != null && k.equalsIgnoreCase(label.trim())) k = null;
            this.hint = k;
        }
        float cx(int w) { return nx * w; }
        float cy(int h) { return ny * h; }
        float r(float u) { return u * 0.54f * scale; }
    }

    private final BrcTouchActivity activity;
    private final Handler uiHandler = new Handler(Looper.getMainLooper());

    private final Paint bgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint activePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint editPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint strokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint editStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint knobPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint knobRingPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint hudBgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint hudTextPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint hudFpsPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint padBgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint padActivePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint padStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint padTextPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
private final Paint btnBgPaint=new Paint(Paint.ANTI_ALIAS_FLAG),btnActivePaint=new Paint(Paint.ANTI_ALIAS_FLAG),btnStrokePaint=new Paint(Paint.ANTI_ALIAS_FLAG),btnKnobPaint=new Paint(Paint.ANTI_ALIAS_FLAG),btnKnobRingPaint=new Paint(Paint.ANTI_ALIAS_FLAG),btnTextPaint=new Paint(Paint.ANTI_ALIAS_FLAG);
private final Paint badgeBgPaint=new Paint(Paint.ANTI_ALIAS_FLAG),badgeTextPaint=new Paint(Paint.ANTI_ALIAS_FLAG);

    private final RectF padToggleRect = new RectF();
    private final RectF skipBtnRect = new RectF();
    private final RectF editToggleRect = new RectF();
    private final RectF addBtnRect = new RectF();
    private final RectF modeBtnRect = new RectF();
    private final RectF resBtnRect = new RectF();
    private final RectF fpsBtnRect = new RectF();
    private final RectF camBtnRect = new RectF();
    private final RectF savBtnRect = new RectF();
    private final RectF modBtnRect = new RectF();
    private final RectF resetBtnRect = new RectF();
    private final RectF langBtnRect = new RectF();
private final RectF btnOptRect = new RectF();
    private final RectF hudRect = new RectF();
    private final Path tmpMainPath = new Path(), tmpBadgePath = new Path();
    private final RectF tmpArcRect = new RectF();

    private final List<Btn> buttons = new ArrayList<>();
    private boolean controlsVisible = true;
    private boolean editMode = false;
    private int uiState = BrcTouchActivity.UI_STATE_UNKNOWN;
    private int skipPid = -1;
    private int seqNextPid = -1;
    private float seqNextCx = 0f, seqNextCy = 0f, seqNextR = 50f;
    private int titlePid = -1;
private int uiAlphaPct=100,vibeStrength=45,lastHudFps=-2,lastHudMax=-1,lastHudRam=-1;
private final Vibrator vibrator;
private float btnGlobalScale=1.18f,cachedFpsW=0f,cachedRamW=0f,cachedHudOff=0f,lastHudFree=-1f,lastHudTot=-1f;
private boolean btnOptPreview=false,showKeyHints=true,autoHideGamepad=true,gamepadAutoHidden=false;
private String cachedFpsStr="-- FPS",cachedRamStr=" | RAM --";

    private int viewW = 1, viewH = 1;
    private float unit = 100f;

    private int inputMode = MODE_HYBRID;
    private boolean langEn = !"ru".equalsIgnoreCase(Locale.getDefault().getLanguage());

    boolean isEnglish() {
        return langEn;
    }

    private String tr(String ru, String en) {
        return langEn ? en : ru;
    }

    private String[] aspectLabels() {
        return langEn ? new String[] {
            "Fullscreen (Native)",
            "16:9 (Widescreen)",
            "16:10 (Wide)",
            "4:3 (Classic / Space for buttons)",
            "5:4 (Squarer)",
            "21:9 (Ultrawide)"
        } : new String[] {
            "Полный экран (Нативный)",
            "16:9 (Широкоэкранный)",
            "16:10 (Wide)",
            "4:3 (Классика / Место для кнопок)",
            "5:4 (Квадратнее)",
            "21:9 (Ультраширокий)"
        };
    }

    private String[] scaleLabels() {
        return langEn ? new String[] {
            "100% — Native quality",
            "85% — Slight FPS boost",
            "75% — Recommended (FPS balance)",
            "60% — High FPS",
            "50% — Very Low",
            "35% — Ultra Low",
            "25% — Extreme Low (Test CPU limit)"
        } : new String[] {
            "100% — Нативное качество",
            "85% — Лёгкий буст FPS",
            "75% — Рекомендуется (Баланс FPS)",
            "60% — Высокий FPS",
            "50% — Очень низкое",
            "35% — Ультра низкое",
            "25% — Минимум (тест упора в CPU)"
        };
    }
    private boolean showHud = true;
    private boolean camInvertY = false;
    private boolean hybridUseStick = false;

    private int aspectIdx = 0;      // 0=Native, 1=16:9, 2=16:10, 3=4:3, 4=5:4, 5=21:9
    private int renderScalePct = 100;
    private boolean stretchDisplay = false;

    private int gfxRenderer = 0;      // 0=Auto, 1=Vulkan, 2=GLES3 (restart)
    private int gfxTargetFps = 0;     // 0=game default, -1=uncapped, 30/45/60/90/120
    private int gfxVsync = -1;        // -1=default, 0=off, 1=on, 2=half
    private int gfxMaxQueued = -1;    // -1=default, 1/2/3
    private int gfxPostProcess = 0;   // 0=default, 1=no PP-AA, 2=off
    private int gfxMsaa = -1;         // -1=default, 0/2/4
    private int gfxShadows = -1;      // -1=default, 0=off, 1=hard, 2=soft
    private int gfxShadowRes = -1;    // -1=default, 0=low, 1=med, 2=high, 3=veryhigh
    private int gfxShadowCasc = -1;   // -1=default, 1/2/4
    private float gfxShadowDist = 0f; // 0=default, 12/20/30/50
    private float gfxLodBias = 0f;    // 0=default, 0.5/0.75/1.0/1.5/2.0
    private float gfxFarClip = 0f;    // 0=default, 120/200/350/600
    private int gfxAniso = -1;        // -1=default, 0=off, 1=enable, 2=force
    private int gfxDynBones = 0;      // 0=on(default), 1=off

    private float modFov = 0f;
    private float modSpeedMult = 1.0f;
    private float modJumpMult = 1.0f;
    private boolean modInfBoost = false;
    private boolean modNoPolice = false;
    private boolean modConfigPushed = false;

    private boolean stickEnabled = true;
    private float stickNx = 0.151f, stickNy = 0.748f, stickScale = 1.10f;
    private float knobX, knobY;
    private int stickPid = -1;
    private boolean wHeld, aHeld, sHeld, dHeld;

    private int camPid = -1;
    private float camLastX, camLastY;
    private float camSens = 2.20f;
    private float camBoost = 1.90f;
    private float pendingCamDx = 0f, pendingCamDy = 0f;
    private float smoothCamX = 0f, smoothCamY = 0f;
    private long lastCamMoveMs = 0L;
    private long prevCamEventMs = 0L;

    private float sentMoveX = 0f, sentMoveY = 0f;
    private float sentCamX = 0f, sentCamY = 0f;
    private boolean virtualEnabledState = false;
    private boolean mouseHookState = false;

    private int editPid = -1;
    private boolean editDraggingStick = false;
    private Btn editDraggingBtn = null;
    private float editDownX, editDownY, editStartNx, editStartNy;
    private boolean editMoved = false;

    private float currentFps = -1f;
    private float currentMaxMs = -1f;
    private boolean fpsLoopActive = false;
    private volatile int appRamMb = 0;
    private volatile float freeRamGb = 0f;
    private volatile float totalRamGb = 0f;
    private volatile boolean ramThreadActive = false;
    private Thread ramThread = null;

    private final Runnable camStopRunnable = new Runnable() {
        @Override public void run() {
            setAnalogCamera(0f, 0f);
        }
    };

    private final Choreographer.FrameCallback frameCallback = new Choreographer.FrameCallback() {
        @Override public void doFrame(long frameTimeNanos) {
            if (!fpsLoopActive) return;
            flushCameraFrame();
            Choreographer.getInstance().postFrameCallback(this);
        }
    };

    private final Runnable hudTickRunnable = new Runnable() {
        @Override public void run() {
            syncVirtualMode();
            if (showHud) {
                long packed = activity.getUnityFpsPacked();
                if ((packed & (1L << 62)) != 0L) {
                    currentFps = (int)(packed & 0xFFFFFFL) / 10f;
                    currentMaxMs = (int)((packed >>> 24) & 0xFFFFFFL) / 10f;
                } else {
                    currentFps = -1f;
                    currentMaxMs = -1f;
                }
                updateHudCache(false);
                if (!editMode) invalidate();
            }
            uiHandler.postDelayed(this, showHud ? 500 : 1000);
        }
    };

    public TouchControlsView(BrcTouchActivity activity) {
        super(activity);
        this.activity = activity; this.vibrator=(Vibrator)activity.getSystemService(Context.VIBRATOR_SERVICE);
        setFocusable(false);
        setFocusableInTouchMode(false);

        bgPaint.setColor(0x55121822);
        bgPaint.setStyle(Paint.Style.FILL);

        activePaint.setColor(0x992898FF);
        activePaint.setStyle(Paint.Style.FILL);

        editPaint.setColor(0x77352410);
        editPaint.setStyle(Paint.Style.FILL);

        strokePaint.setColor(0x99FFFFFF);
        strokePaint.setStyle(Paint.Style.STROKE);

        editStrokePaint.setColor(0xEEFFAA22);
        editStrokePaint.setStyle(Paint.Style.STROKE);

        knobPaint.setColor(0x99E8F2FF);
        knobPaint.setStyle(Paint.Style.FILL);

        knobRingPaint.setColor(0xDDFFFFFF);
        knobRingPaint.setStyle(Paint.Style.STROKE);

        textPaint.setColor(0xEEFFFFFF);
        textPaint.setTextAlign(Paint.Align.CENTER);
        textPaint.setFakeBoldText(true);

        hudBgPaint.setColor(0x880C1018);
        hudBgPaint.setStyle(Paint.Style.FILL);

        hudTextPaint.setColor(0xE8D8E4F0);
        hudTextPaint.setTypeface(Typeface.MONOSPACE);
        hudTextPaint.setFakeBoldText(true);
        hudTextPaint.setTextAlign(Paint.Align.LEFT);

        hudFpsPaint.setColor(0xFF55FF88);
        hudFpsPaint.setTypeface(Typeface.MONOSPACE);
        hudFpsPaint.setFakeBoldText(true);
        hudFpsPaint.setTextAlign(Paint.Align.LEFT);

        padBgPaint.setColor(0x28121822);
        padBgPaint.setStyle(Paint.Style.FILL);

        padActivePaint.setColor(0x4D2898FF);
        padActivePaint.setStyle(Paint.Style.FILL);

        padStrokePaint.setColor(0x4DFFFFFF);
        padStrokePaint.setStyle(Paint.Style.STROKE);

        padTextPaint.setColor(0x4DFFFFFF);
        padTextPaint.setTextAlign(Paint.Align.CENTER);
        padTextPaint.setFakeBoldText(true); initBtnPaints();
    }
private void initBtnPaints(){
btnBgPaint.setStyle(Paint.Style.FILL);btnActivePaint.setStyle(Paint.Style.FILL);
btnStrokePaint.setStyle(Paint.Style.STROKE);btnKnobPaint.setStyle(Paint.Style.FILL);
btnKnobRingPaint.setStyle(Paint.Style.STROKE);
btnTextPaint.setTextAlign(Paint.Align.CENTER);btnTextPaint.setFakeBoldText(true);
badgeBgPaint.setStyle(Paint.Style.FILL);badgeTextPaint.setTextAlign(Paint.Align.CENTER);badgeTextPaint.setFakeBoldText(true);
applyBtnStyle();
}
private void applyBtnStyle(){
float a=clampInt(uiAlphaPct,15,100)/100f;
btnBgPaint.setColor((Math.round(0x55*a)<<24)|0x121822);
btnActivePaint.setColor((Math.round(0x99*a)<<24)|0x2898FF);
btnStrokePaint.setColor((Math.round(0x99*a)<<24)|0xFFFFFF);
btnKnobPaint.setColor((Math.round(0x99*a)<<24)|0xE8F2FF);
btnKnobRingPaint.setColor((Math.round(0xDD*a)<<24)|0xFFFFFF);
btnTextPaint.setColor((Math.round(0xEE*a)<<24)|0xFFFFFF);
badgeBgPaint.setColor((Math.round(0xCC*a)<<24)|0x0E141D);
badgeTextPaint.setColor((Math.round(0xEE*a)<<24)|0xFFFFFF);
btnTextPaint.setTextSize(unit*0.24f*clamp(btnGlobalScale,0.65f,1.35f));
}
private void vibrateBtn(int str){
if(str<=0||vibrator==null)return;
try{
if(!vibrator.hasVibrator())return;
long d=Math.max(8L,Math.round(6f+str*0.28f));
if(Build.VERSION.SDK_INT>=26){
int amp=vibrator.hasAmplitudeControl()?clampInt((str*255)/100,1,255):VibrationEffect.DEFAULT_AMPLITUDE;
vibrator.vibrate(VibrationEffect.createOneShot(d,amp));
}else vibrator.vibrate(d);
}catch(Throwable ignored){}
}
private void updateHudCache(boolean force){
int f10=currentFps>=0f?Math.round(currentFps*10f):-1;
int m1=currentMaxMs>=0f?Math.round(currentMaxMs):-1;
if(force||f10!=lastHudFps||m1!=lastHudMax){
lastHudFps=f10;
lastHudMax=m1;
if(currentFps>=0f){
int f=Math.round(currentFps);
float avgMs=currentFps>0.5f?(1000f/currentFps):99.9f;
if(currentMaxMs>=0f){
cachedFpsStr=String.format(Locale.US,"%d FPS %.1fms (max %dms)",f,avgMs,Math.round(currentMaxMs));
}else{
cachedFpsStr=String.format(Locale.US,"%d FPS %.1fms",f,avgMs);
}
boolean spike=(currentMaxMs>avgMs*1.65f&&currentMaxMs>24f);
hudFpsPaint.setColor(f>=50?(spike?0xFFFFCC33:0xFF55FF88):(f>=30?0xFFFFCC33:0xFFFF5555));
}else{cachedFpsStr="-- FPS";hudFpsPaint.setColor(0xFFCCCCCC);}
cachedFpsW=hudFpsPaint.measureText(cachedFpsStr);
}
if(force||appRamMb!=lastHudRam||Math.abs(freeRamGb-lastHudFree)>=0.05f||Math.abs(totalRamGb-lastHudTot)>=0.5f){
lastHudRam=appRamMb;lastHudFree=freeRamGb;lastHudTot=totalRamGb;
cachedRamStr=appRamMb>=1024?String.format(Locale.US," | RAM %.2fG (%.1f/%.0fG)",appRamMb/1024f,freeRamGb,totalRamGb):String.format(Locale.US," | RAM %dM (%.1f/%.0fG)",appRamMb,freeRamGb,totalRamGb);
cachedRamW=hudTextPaint.measureText(cachedRamStr);
}
}

    private boolean isInMenuState() {
        return uiState == BrcTouchActivity.UI_STATE_MENU || uiState == BrcTouchActivity.UI_STATE_TITLE;
    }

    private boolean isInSequenceState() {
        return uiState == BrcTouchActivity.UI_STATE_SEQUENCE;
    }

    private boolean isControlsActive() {
        return controlsVisible && !gamepadAutoHidden && (editMode || (!isInMenuState() && !isInSequenceState()));
    }

    void onPhysicalGamepadInput() {
        if (!autoHideGamepad || editMode || !controlsVisible || gamepadAutoHidden) return;
        gamepadAutoHidden = true;
        releaseAll();
    }

    void onScreenTouchInput(float x, float y) {
        if (!gamepadAutoHidden) return;
        if (padToggleRect.contains(x, y)) return;
        gamepadAutoHidden = false;
        syncVirtualMode();
        updateFpsLoop();
        invalidate();
    }

    private final Runnable uiPollRunnable = new Runnable() {
        @Override public void run() {
            if (!isAttachedToWindow()) return;
            int st = activity.getUiState();
            if (st != uiState) {
                boolean wasActive = isControlsActive();
                uiState = st;
                boolean nowActive = isControlsActive();
                if (wasActive && !nowActive && !editMode) {
                    releaseAll();
                } else {
                    syncVirtualMode();
                }
                updateFpsLoop();
                invalidate();
            }
            uiHandler.postDelayed(this, 50);
        }
    };

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        uiHandler.removeCallbacks(hudTickRunnable);
        uiHandler.postDelayed(hudTickRunnable, 500);
        uiHandler.removeCallbacks(uiPollRunnable);
        uiHandler.postDelayed(uiPollRunnable, 50);
        updateFpsLoop();
    }

    @Override
    protected void onDetachedFromWindow() {
        fpsLoopActive = false;
        stopRamSampler();
        try { Choreographer.getInstance().removeFrameCallback(frameCallback); } catch (Throwable ignored) { }
        uiHandler.removeCallbacks(hudTickRunnable);
        uiHandler.removeCallbacks(uiPollRunnable);
        uiHandler.removeCallbacks(camStopRunnable);
        super.onDetachedFromWindow();
    }

    private void updateFpsLoop() {
        boolean want = isAttachedToWindow() && isControlsActive();
        if (want && !fpsLoopActive) {
            fpsLoopActive = true;
            Choreographer.getInstance().postFrameCallback(frameCallback);
        } else if (!want && fpsLoopActive) {
            fpsLoopActive = false;
            try { Choreographer.getInstance().removeFrameCallback(frameCallback); } catch (Throwable ignored) { }
        }
        if (isAttachedToWindow() && showHud) startRamSampler();
        else stopRamSampler();
    }

    private float stickCx() { return stickNx * viewW; }
    private float stickCy() { return stickNy * viewH; }
    private float stickR() { return unit * 1.40f * stickScale; }
    private float knobR() { return unit * 0.50f * stickScale; }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        if (w <= 0 || h <= 0) return;
        viewW = w;
        viewH = h;
        unit = Math.min(w, h) / 10f;

        strokePaint.setStrokeWidth(Math.max(2f, unit * 0.028f));
        padStrokePaint.setStrokeWidth(Math.max(2f, unit * 0.028f));
        editStrokePaint.setStrokeWidth(Math.max(3f, unit * 0.04f));
        knobRingPaint.setStrokeWidth(Math.max(2f, unit * 0.025f));
btnStrokePaint.setStrokeWidth(strokePaint.getStrokeWidth());btnKnobRingPaint.setStrokeWidth(knobRingPaint.getStrokeWidth());
        textPaint.setTextSize(unit * 0.24f);
        padTextPaint.setTextSize(unit * 0.24f);
        hudTextPaint.setTextSize(unit * 0.23f);
        hudFpsPaint.setTextSize(unit * 0.23f);
Paint.FontMetrics hfm=hudTextPaint.getFontMetrics();cachedHudOff=-(hfm.ascent+hfm.descent)*0.5f;applyBtnStyle();updateHudCache(true);

        float bw = unit * 0.82f, mw = unit * 0.96f, bh = unit * 0.46f, gap = unit * 0.06f, top = unit * 0.14f;
        float cx = w * 0.5f;
        float padLeft = unit * 0.18f;
        padToggleRect.set(padLeft, top, padLeft + bw, top + bh);
        editToggleRect.set(cx - bw * 0.5f, top, cx + bw * 0.5f, top + bh);

        resBtnRect.set(editToggleRect.left - bw - gap, top, editToggleRect.left - gap, top + bh);
        modeBtnRect.set(resBtnRect.left - mw - gap, top, resBtnRect.left - gap, top + bh);
        addBtnRect.set(modeBtnRect.left - bw - gap, top, modeBtnRect.left - gap, top + bh);
        savBtnRect.set(addBtnRect.left - bw - gap, top, addBtnRect.left - gap, top + bh);

        fpsBtnRect.set(editToggleRect.right + gap, top, editToggleRect.right + bw + gap, top + bh);
        camBtnRect.set(fpsBtnRect.right + gap, top, fpsBtnRect.right + bw + gap, top + bh);
        modBtnRect.set(camBtnRect.right + gap, top, camBtnRect.right + bw + gap, top + bh);
        resetBtnRect.set(modBtnRect.right + gap, top, modBtnRect.right + bw + gap, top + bh);
        float lw = unit * 0.66f;
        langBtnRect.set(resetBtnRect.right + gap, top, resetBtnRect.right + lw + gap, top + bh);
btnOptRect.set(langBtnRect.right+gap,top,langBtnRect.right+bw+gap,top+bh);

        float sw = unit * 1.45f, sh = unit * 0.54f, rightMargin = unit * 0.20f;
        skipBtnRect.set(w - rightMargin - sw, top, w - rightMargin, top + sh);
        seqNextR = unit * 0.56f;
        seqNextCx = w - unit * 0.85f;
        seqNextCy = h - unit * 0.80f;

        if (buttons.isEmpty()) {
            if (!loadLayout()) loadDefaultLayout();
            updateFpsLoop();
        }
        knobX = stickCx();
        knobY = stickCy();

        if (aspectIdx != 0 || renderScalePct < 100 || stretchDisplay) {
            uiHandler.post(new Runnable() {
                @Override public void run() {
                    activity.applyDisplayMode(viewW, viewH, aspectIdx, renderScalePct, stretchDisplay);
                }
            });
        }
    }

    private void loadDefaultLayout() {
        buttons.clear();
        stickEnabled = true;
        stickNx = 0.151f;
        stickNy = 0.748f;
        stickScale = 1.10f;
        camSens = 2.20f;
        camBoost = 1.90f;
        camInvertY = false;
        hybridUseStick = false;
        btnGlobalScale = 1.18f;
        uiAlphaPct = 100;
        vibeStrength = 45;
        showKeyHints = true;
        autoHideGamepad = true;
        applyBtnStyle();

        buttons.add(new Btn("\u25B2", 0.114f, 0.275f, 0.85f, KeyEvent.KEYCODE_DPAD_UP, 0, BrcTouchActivity.BTN_PHONE_UP));
        buttons.add(new Btn("\u25BC", 0.115f, 0.489f, 0.85f, KeyEvent.KEYCODE_DPAD_DOWN, 0, BrcTouchActivity.BTN_PHONE_DOWN));
        buttons.add(new Btn("\u25C0", 0.064f, 0.377f, 0.85f, KeyEvent.KEYCODE_DPAD_LEFT, 0, BrcTouchActivity.BTN_PHONE_LEFT));
        buttons.add(new Btn("\u25B6", 0.161f, 0.378f, 0.85f, KeyEvent.KEYCODE_DPAD_RIGHT, 0, BrcTouchActivity.BTN_PHONE_RIGHT));

        buttons.add(new Btn("ESC", 0.065f, 0.111f, 0.90f, KeyEvent.KEYCODE_ESCAPE, 0, BrcTouchActivity.BTN_PAUSE));
        buttons.add(new Btn("OK", 0.135f, 0.111f, 0.90f, KeyEvent.KEYCODE_ENTER, 0, BrcTouchActivity.BTN_MENU_CONFIRM));
        buttons.add(new Btn("DNC", 0.212f, 0.111f, 0.95f, KeyEvent.KEYCODE_F, 0, BrcTouchActivity.BTN_DANCE));

        buttons.add(new Btn("JMP", 0.869f, 0.771f, 1.46f, KeyEvent.KEYCODE_SPACE, 0, BrcTouchActivity.BTN_JUMP));
        buttons.add(new Btn("BST", 0.768f, 0.884f, 1.11f, KeyEvent.KEYCODE_SHIFT_LEFT, 0, BrcTouchActivity.BTN_BOOST));
        buttons.add(new Btn("SLD", 0.887f, 0.495f, 1.06f, KeyEvent.KEYCODE_CTRL_LEFT, 0, BrcTouchActivity.BTN_SLIDE));
        buttons.add(new Btn("SPR", 0.963f, 0.554f, 1.06f, KeyEvent.KEYCODE_E, 0, BrcTouchActivity.BTN_SPRAY));
        buttons.add(new Btn("BRD", 0.727f, 0.446f, 0.95f, KeyEvent.KEYCODE_Q, 0, BrcTouchActivity.BTN_STYLE));
        buttons.add(new Btn("T1", 0.864f, 0.288f, 0.95f, KeyEvent.KEYCODE_J, 0, BrcTouchActivity.BTN_TRICK1));
        buttons.add(new Btn("T2", 0.953f, 0.327f, 0.95f, KeyEvent.KEYCODE_K, 0, BrcTouchActivity.BTN_TRICK2));
        buttons.add(new Btn("T3", 0.802f, 0.431f, 0.95f, KeyEvent.KEYCODE_L, 0, BrcTouchActivity.BTN_TRICK3));
    }

    private void saveLayout() {
        try {
            JSONObject root = new JSONObject();
            root.put("layoutVer", 3);
            root.put("modFov", modFov);
            root.put("modSpeedMult", modSpeedMult);
            root.put("modJumpMult", modJumpMult);
            root.put("modInfBoost", modInfBoost);
            root.put("modNoPolice", modNoPolice);
            root.put("stickEnabled", stickEnabled);
            root.put("stickNx", stickNx);
            root.put("stickNy", stickNy);
            root.put("stickScale", stickScale);
            root.put("camSens", camSens);
            root.put("camBoost", camBoost);
            root.put("inputMode", inputMode);
            root.put("lang", langEn ? "en" : "ru");
            root.put("showHud", showHud);
            root.put("camInvertY", camInvertY);
            root.put("hybridUseStick", hybridUseStick);
            root.put("aspectIdx", aspectIdx);
            root.put("renderScalePct", renderScalePct);
            root.put("gfxRenderer", gfxRenderer);
            root.put("gfxTargetFps", gfxTargetFps);
            root.put("gfxVsync", gfxVsync);
            root.put("gfxMaxQueued", gfxMaxQueued);
            root.put("gfxPostProcess", gfxPostProcess);
            root.put("gfxMsaa", gfxMsaa);
            root.put("gfxShadows", gfxShadows);
            root.put("gfxShadowRes", gfxShadowRes);
            root.put("gfxShadowCasc", gfxShadowCasc);
            root.put("gfxShadowDist", gfxShadowDist);
            root.put("gfxLodBias", gfxLodBias);
            root.put("gfxFarClip", gfxFarClip);
            root.put("gfxAniso", gfxAniso);
            root.put("gfxDynBones", gfxDynBones);
            root.put("stretchDisplay", stretchDisplay);root.put("btnGlobalScale",btnGlobalScale);root.put("uiAlphaPct",uiAlphaPct);root.put("vibeStrength",vibeStrength);root.put("showKeyHints",showKeyHints);root.put("autoHideGamepad",autoHideGamepad);
            JSONArray arr = new JSONArray();
            for (Btn b : buttons) {
                JSONObject o = new JSONObject();
                o.put("label", b.label);
                o.put("nx", b.nx);
                o.put("ny", b.ny);
                o.put("scale", b.scale);
                o.put("keyCode", b.keyCode);
                o.put("mouseBtn", b.mouseBtn);
                o.put("vAction", b.vAction);
                arr.put(o);
            }
            root.put("buttons", arr);
            SharedPreferences sp = activity.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
            sp.edit().putString(KEY_LAYOUT, root.toString()).putInt("gfx_renderer", gfxRenderer).commit();
        } catch (Exception ignored) { }
    }

    private boolean loadLayout() {
        try {
            SharedPreferences sp = activity.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
            String json = sp.getString(KEY_LAYOUT, null);
            if (json == null || json.isEmpty()) return false;
            JSONObject root = new JSONObject(json);
            stickEnabled = root.optBoolean("stickEnabled", true);
            stickNx = (float) root.optDouble("stickNx", 0.151);
            stickNy = (float) root.optDouble("stickNy", 0.748);
            stickScale = (float) root.optDouble("stickScale", 1.10);
            int layoutVer = root.optInt("layoutVer", 1);
            camSens = (float) root.optDouble("camSens", 2.20);
            camBoost = (float) root.optDouble("camBoost", 1.90);
            if (layoutVer < 2) {
                camSens = clamp(camSens * (9.5f / 34.0f), 0.70f, 1.80f);
                camBoost = 1.00f;
            }
            int rawMode = root.optInt("inputMode", MODE_HYBRID);
            inputMode = (rawMode < MODE_HYBRID || rawMode > MODE_PC) ? MODE_HYBRID : rawMode;
            if (root.has("lang")) {
                langEn = "en".equalsIgnoreCase(root.optString("lang", "ru"));
            }
            showHud = root.optBoolean("showHud", true);
            camInvertY = root.optBoolean("camInvertY", false);
            hybridUseStick = root.optBoolean("hybridUseStick", false);
            aspectIdx = clampInt(root.optInt("aspectIdx", 0), 0, ASPECT_COUNT - 1);
            renderScalePct = clampInt(root.optInt("renderScalePct", 100), 25, 100);
            gfxRenderer = clampInt(root.optInt("gfxRenderer", 0), 0, 2);
            gfxTargetFps = root.optInt("gfxTargetFps", 0);
            gfxVsync = clampInt(root.optInt("gfxVsync", -1), -1, 2);
            gfxMaxQueued = clampInt(root.optInt("gfxMaxQueued", -1), -1, 3);
            gfxPostProcess = clampInt(root.optInt("gfxPostProcess", 0), 0, 2);
            gfxMsaa = root.optInt("gfxMsaa", -1);
            gfxShadows = clampInt(root.optInt("gfxShadows", -1), -1, 2);
            gfxShadowRes = clampInt(root.optInt("gfxShadowRes", -1), -1, 3);
            gfxShadowCasc = root.optInt("gfxShadowCasc", -1);
            gfxShadowDist = (float) root.optDouble("gfxShadowDist", 0.0);
            gfxLodBias = (float) root.optDouble("gfxLodBias", 0.0);
            gfxFarClip = (float) root.optDouble("gfxFarClip", 0.0);
            gfxAniso = clampInt(root.optInt("gfxAniso", -1), -1, 2);
            gfxDynBones = clampInt(root.optInt("gfxDynBones", 0), 0, 1);
            stretchDisplay = root.optBoolean("stretchDisplay", false);btnGlobalScale=clamp((float)root.optDouble("btnGlobalScale",1.18),0.5f,1.8f);uiAlphaPct=clampInt(root.optInt("uiAlphaPct",100),15,100);vibeStrength=clampInt(root.optInt("vibeStrength",45),0,100);showKeyHints=root.optBoolean("showKeyHints",true);autoHideGamepad=root.optBoolean("autoHideGamepad",true);applyBtnStyle();
            modFov = (float) root.optDouble("modFov", 0.0);
            modSpeedMult = clamp((float) root.optDouble("modSpeedMult", 1.0), 1.0f, 2.5f);
            modJumpMult = clamp((float) root.optDouble("modJumpMult", 1.0), 1.0f, 2.0f);
            modInfBoost = root.optBoolean("modInfBoost", false);
            modNoPolice = root.optBoolean("modNoPolice", false);
            JSONArray arr = root.getJSONArray("buttons");
            buttons.clear();
            for (int i = 0; i < arr.length(); i++) {
                JSONObject o = arr.getJSONObject(i);
                String lbl = o.getString("label");
                int kc = o.getInt("keyCode");
                int mb = o.optInt("mouseBtn", 0);
                int va = o.has("vAction") ? o.optInt("vAction", -1) : inferVAction(kc, lbl);
                if (layoutVer < 3 && (va == BrcTouchActivity.BTN_TRICK1 || va == BrcTouchActivity.BTN_TRICK2 || va == BrcTouchActivity.BTN_TRICK3)) {
                    mb = 0;
                }
                buttons.add(new Btn(
                    lbl,
                    (float) o.getDouble("nx"),
                    (float) o.getDouble("ny"),
                    (float) o.optDouble("scale", 1.0),
                    kc,
                    mb,
                    va
                ));
            }
            if (layoutVer < 3) saveLayout();
            return true;
        } catch (Exception ignored) {
            return false;
        }
    }

    private String shortModeLabel() {
        if (inputMode == MODE_HYBRID) return "M:HYB";
        if (inputMode == MODE_GAMEPAD) return "M:PAD";
        return "M:PC";
    }

    private boolean wantsVirtualController() {
        if (editMode) return false;
        if (uiState == BrcTouchActivity.UI_STATE_SEQUENCE || uiState == BrcTouchActivity.UI_STATE_TITLE) {
            return true;
        }
        return isControlsActive() && (inputMode == MODE_HYBRID || inputMode == MODE_GAMEPAD);
    }

    private void syncVirtualMode() {
        boolean ready = activity.isBridgeReady();
        if (ready && !modConfigPushed) {
            activity.applyModConfig(modFov, modInfBoost, modSpeedMult, modJumpMult, modNoPolice);
            pushGraphicsConfig();
            activity.autoLoadStartupPlugins();
            activity.syncBoundSkinsToNative();
            modConfigPushed = true;
        }
        boolean want = wantsVirtualController() && ready;
        if (want != virtualEnabledState) {
            if (!want) {
                setAnalogMove(0f, 0f);
                setAnalogCamera(0f, 0f);
            }
            activity.setVirtualEnabled(want);
            virtualEnabledState = want;
        }
        boolean wantMouse = isControlsActive() && !editMode
            && (inputMode == MODE_PC || (inputMode == MODE_HYBRID && !hybridUseStick))
            && ready;
        if (wantMouse != mouseHookState) {
            activity.resetCameraDelta();
            activity.setMouseHookEnabled(wantMouse);
            mouseHookState = wantMouse;
        }
    }

    private void flushCameraFrame() {
        if (!isControlsActive() || editMode) {
            pendingCamDx = 0f;
            pendingCamDy = 0f;
            smoothCamX = 0f;
            smoothCamY = 0f;
            setAnalogCamera(0f, 0f);
            return;
        }

        boolean useStickCam = (inputMode == MODE_GAMEPAD || (inputMode == MODE_HYBRID && hybridUseStick)) && activity.isBridgeReady();
        if (useStickCam) {
            float dx = pendingCamDx;
            float dy = pendingCamDy;
            pendingCamDx = 0f;
            pendingCamDy = 0f;
            long now = SystemClock.uptimeMillis();
            if (dx != 0f || dy != 0f) {
                float norm = (float) (Math.hypot(dx, dy) / Math.max(1f, unit * 0.20f));
                float accel = (inputMode == MODE_HYBRID) ? (1.0f + Math.min(3.5f, norm * 0.85f) * Math.max(0f, camBoost - 0.5f)) : 1.0f;
                float div = Math.max(1f, unit * 0.08f);
                float maxAxis = (inputMode == MODE_HYBRID) ? 35.0f : 1.0f;
                float tx = clamp((dx / div) * camSens * accel, -maxAxis, maxAxis);
                float ty = clamp(((camInvertY ? dy : -dy) / div) * camSens * accel, -maxAxis, maxAxis);
                smoothCamX = smoothCamX * 0.20f + tx * 0.80f;
                smoothCamY = smoothCamY * 0.20f + ty * 0.80f;
                setAnalogCamera(smoothCamX, smoothCamY);
            } else if (camPid != -1 && (now - lastCamMoveMs) <= 45L) {
                smoothCamX *= 0.72f;
                smoothCamY *= 0.72f;
                setAnalogCamera(smoothCamX, smoothCamY);
            } else {
                smoothCamX = 0f;
                smoothCamY = 0f;
                setAnalogCamera(0f, 0f);
            }
        } else {
            pendingCamDx = 0f;
            pendingCamDy = 0f;
            setAnalogCamera(0f, 0f);
        }
    }

    private synchronized void startRamSampler() {
        if (ramThreadActive) return;
        ramThreadActive = true;
        ramThread = new Thread(new Runnable() {
            @Override public void run() {
                long pageSize = 4096L;
                try { pageSize = Os.sysconf(OsConstants._SC_PAGESIZE); } catch (Throwable ignored) { }
                while (ramThreadActive) {
                    sampleRamBg(pageSize);
                    try { Thread.sleep(1500L); } catch (InterruptedException ignored) { break; }
                }
            }
        }, "brc-ram-sampler");
        ramThread.setDaemon(true);
        ramThread.setPriority(Thread.MIN_PRIORITY);
        ramThread.start();
    }

    private synchronized void stopRamSampler() {
        ramThreadActive = false;
        if (ramThread != null) {
            ramThread.interrupt();
            ramThread = null;
        }
    }

    private void sampleRamBg(long pageSize) {
        try {
            try (BufferedReader br = new BufferedReader(new FileReader("/proc/self/statm"))) {
                String line = br.readLine();
                if (line != null) {
                    String[] parts = line.trim().split("\\s+");
                    if (parts.length >= 2) {
                        long rssPages = Long.parseLong(parts[1]);
                        appRamMb = (int) Math.max(0L, (rssPages * pageSize) / (1024L * 1024L));
                    }
                }
            } catch (Throwable ignored) { }

            ActivityManager am = (ActivityManager) activity.getSystemService(Context.ACTIVITY_SERVICE);
            if (am != null) {
                ActivityManager.MemoryInfo mi = new ActivityManager.MemoryInfo();
                am.getMemoryInfo(mi);
                freeRamGb = mi.availMem / (1024f * 1024f * 1024f);
                totalRamGb = mi.totalMem / (1024f * 1024f * 1024f);
            }
        } catch (Throwable ignored) { }
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);

        if (!editMode && isInSequenceState()) {
            canvas.drawRoundRect(skipBtnRect, 18f, 18f, skipPid != -1 ? activePaint : bgPaint);
            canvas.drawRoundRect(skipBtnRect, 18f, 18f, strokePaint);
            drawCenteredText(canvas, tr("ПРОПУСК", "SKIP"), skipBtnRect.centerX(), skipBtnRect.centerY());
            canvas.drawCircle(seqNextCx, seqNextCy, seqNextR, seqNextPid != -1 ? activePaint : bgPaint);
            canvas.drawCircle(seqNextCx, seqNextCy, seqNextR, strokePaint);
            drawCenteredText(canvas, "A", seqNextCx, seqNextCy);
            if (showHud) drawHud(canvas);
            return;
        }
        if (!editMode && uiState == BrcTouchActivity.UI_STATE_TITLE) {
            if (showHud) drawHud(canvas);
            return;
        }

        Paint topStroke = editMode ? editStrokePaint : strokePaint;
        canvas.drawRoundRect(padToggleRect, 18f, 18f, (controlsVisible && !gamepadAutoHidden) ? padBgPaint : padActivePaint);
        canvas.drawRoundRect(padToggleRect, 18f, 18f, editMode ? editStrokePaint : padStrokePaint);
        String padLabel = !controlsVisible ? "PAD OFF" : (gamepadAutoHidden ? "PAD GP" : "PAD");
        drawCenteredText(canvas, padLabel, padToggleRect.centerX(), padToggleRect.centerY(), padTextPaint);

        if (editMode || (controlsVisible || uiState == BrcTouchActivity.UI_STATE_MENU)) {
            canvas.drawRoundRect(editToggleRect, 18f, 18f, editMode ? activePaint : bgPaint);
            canvas.drawRoundRect(editToggleRect, 18f, 18f, topStroke);
            drawCenteredText(canvas, editMode ? "DONE" : "EDIT", editToggleRect.centerX(), editToggleRect.centerY());
        }

        if (editMode) {
            canvas.drawRoundRect(addBtnRect, 18f, 18f, bgPaint);
            canvas.drawRoundRect(addBtnRect, 18f, 18f, editStrokePaint);
            canvas.drawRoundRect(savBtnRect, 18f, 18f, bgPaint);
            canvas.drawRoundRect(savBtnRect, 18f, 18f, editStrokePaint);
            drawCenteredText(canvas, "SAV", savBtnRect.centerX(), savBtnRect.centerY());

            drawCenteredText(canvas, "+ ADD", addBtnRect.centerX(), addBtnRect.centerY());

            canvas.drawRoundRect(modeBtnRect, 18f, 18f, bgPaint);
            canvas.drawRoundRect(modeBtnRect, 18f, 18f, editStrokePaint);
            drawCenteredText(canvas, shortModeLabel(), modeBtnRect.centerX(), modeBtnRect.centerY());

            boolean customRes = (aspectIdx != 0 || renderScalePct < 100 || stretchDisplay
                || gfxRenderer != 0 || gfxTargetFps != 0 || gfxVsync >= 0 || gfxMaxQueued > 0
                || gfxPostProcess != 0 || gfxMsaa >= 0 || gfxShadows >= 0 || gfxShadowRes >= 0
                || gfxShadowCasc > 0 || gfxShadowDist > 0.5f || gfxLodBias > 0.05f
                || gfxFarClip > 1f || gfxAniso >= 0 || gfxDynBones != 0);
            canvas.drawRoundRect(resBtnRect, 18f, 18f, customRes ? activePaint : bgPaint);
            canvas.drawRoundRect(resBtnRect, 18f, 18f, editStrokePaint);
            drawCenteredText(canvas, "RES", resBtnRect.centerX(), resBtnRect.centerY());

            canvas.drawRoundRect(fpsBtnRect, 18f, 18f, showHud ? activePaint : bgPaint);
            canvas.drawRoundRect(fpsBtnRect, 18f, 18f, editStrokePaint);
            drawCenteredText(canvas, "FPS", fpsBtnRect.centerX(), fpsBtnRect.centerY());

            canvas.drawRoundRect(camBtnRect, 18f, 18f, bgPaint);
            canvas.drawRoundRect(camBtnRect, 18f, 18f, editStrokePaint);
            drawCenteredText(canvas, "CAM", camBtnRect.centerX(), camBtnRect.centerY());

            boolean modsOn = (modFov >= 45f || modSpeedMult > 1.01f || modJumpMult > 1.01f || modInfBoost || modNoPolice);
            canvas.drawRoundRect(modBtnRect, 18f, 18f, modsOn ? activePaint : bgPaint);
            canvas.drawRoundRect(modBtnRect, 18f, 18f, editStrokePaint);
            drawCenteredText(canvas, "MOD", modBtnRect.centerX(), modBtnRect.centerY());

            canvas.drawRoundRect(resetBtnRect, 18f, 18f, bgPaint);
            canvas.drawRoundRect(resetBtnRect, 18f, 18f, editStrokePaint);
            drawCenteredText(canvas, "RESET", resetBtnRect.centerX(), resetBtnRect.centerY());
            canvas.drawRoundRect(langBtnRect, 18f, 18f, langEn ? activePaint : bgPaint);
            canvas.drawRoundRect(langBtnRect, 18f, 18f, editStrokePaint);
            drawCenteredText(canvas, langEn ? "EN" : "RU", langBtnRect.centerX(), langBtnRect.centerY());
canvas.drawRoundRect(btnOptRect,18f,18f,bgPaint);canvas.drawRoundRect(btnOptRect,18f,18f,editStrokePaint);drawCenteredText(canvas,"BTN",btnOptRect.centerX(),btnOptRect.centerY());
        }

        if (showHud && !editMode) {
            drawHud(canvas);
        }

        if (!isControlsActive() && !editMode) return;

        boolean ue=editMode&&!btnOptPreview;Paint st=ue?editStrokePaint:btnStrokePaint,fill=ue?editPaint:btnBgPaint;

        if (stickEnabled) {
            float scx = stickCx(), scy = stickCy(), sr = stickR(), kr = knobR();
            canvas.drawCircle(scx, scy, sr, fill);
            canvas.drawCircle(scx, scy, sr, st);
            float kx = editMode ? scx : knobX;
            float ky = editMode ? scy : knobY;
            canvas.drawCircle(kx, ky, kr, stickPid!=-1?btnActivePaint:btnKnobPaint);
            canvas.drawCircle(kx, ky, kr, btnKnobRingPaint);
        }

        for (Btn b : buttons) {
            float cx = b.cx(viewW), cy = b.cy(viewH), r = b.r(unit) * btnGlobalScale;
            boolean down = b.pid != -1 || b == editDraggingBtn;
            Paint bf = down ? btnActivePaint : fill;
            if (showKeyHints && b.hint != null) {
                float br = Math.max(unit * 0.17f, r * 0.34f);
                float bx = cx - r * 0.72f, by = cy + r * 0.72f;
                tmpMainPath.reset();
                tmpMainPath.addCircle(cx, cy, r, Path.Direction.CW);
                tmpBadgePath.reset();
                tmpBadgePath.addCircle(bx, by, br, Path.Direction.CW);
                tmpMainPath.op(tmpBadgePath, Path.Op.DIFFERENCE);
                canvas.drawPath(tmpMainPath, bf);
                canvas.drawCircle(bx, by, br, bf);
                float d = (float) Math.hypot(bx - cx, by - cy);
                if (d > Math.abs(r - br) && d < r + br) {
                    float cosA = clamp((r * r + d * d - br * br) / (2f * r * d), -1f, 1f);
                    float aDeg = (float) Math.toDegrees(Math.acos(cosA));
                    tmpArcRect.set(cx - r, cy - r, cx + r, cy + r);
                    canvas.drawArc(tmpArcRect, 135f + aDeg, 360f - 2f * aDeg, false, st);
                } else {
                    canvas.drawCircle(cx, cy, r, st);
                }
                canvas.drawCircle(bx, by, br, st);
                drawCenteredText(canvas, b.label, cx, cy, btnTextPaint);
                int hl = b.hint.length();
                badgeTextPaint.setTextSize(br * (hl <= 2 ? 0.90f : (hl <= 4 ? 0.62f : 0.48f)));
                drawCenteredText(canvas, b.hint, bx, by, badgeTextPaint);
            } else {
                canvas.drawCircle(cx, cy, r, bf);
                canvas.drawCircle(cx, cy, r, st);
                drawCenteredText(canvas, b.label, cx, cy, btnTextPaint);
            }
        }
    }

private void drawHud(Canvas canvas){
float px=unit*0.16f,bw=cachedFpsW+cachedRamW+px*2f,bh=unit*0.42f;
float rt=(!editMode&&isInSequenceState())?(skipBtnRect.left-unit*0.14f):(viewW-unit*0.18f),tp=unit*0.14f;
hudRect.set(rt-bw,tp,rt,tp+bh);
canvas.drawRoundRect(hudRect,14f,14f,hudBgPaint);canvas.drawRoundRect(hudRect,14f,14f,strokePaint);
float bl=hudRect.centerY()+cachedHudOff;
canvas.drawText(cachedFpsStr,hudRect.left+px,bl,hudFpsPaint);
canvas.drawText(cachedRamStr,hudRect.left+px+cachedFpsW,bl,hudTextPaint);
}
    private void drawCenteredText(Canvas c, String s, float cx, float cy) {
        drawCenteredText(c, s, cx, cy, textPaint);
    }

    private void drawCenteredText(Canvas c, String s, float cx, float cy, Paint p) {
        Paint.FontMetrics fm = p.getFontMetrics();
        c.drawText(s, cx, cy - (fm.ascent + fm.descent) * 0.5f, p);
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        int action = e.getActionMasked();
        int idx = e.getActionIndex();
        int pid = e.getPointerId(idx);

        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            float x = e.getX(idx);
            float y = e.getY(idx);

            if (!editMode && isInSequenceState()) {
                if (skipPid == -1 && skipBtnRect.contains(x, y)) {
                    skipPid = pid;vibrateBtn(vibeStrength);
                    syncVirtualMode();
                    activity.setVirtualButton(BrcTouchActivity.BTN_MENU_SKIP, true);
                    activity.setVirtualButton(BrcTouchActivity.BTN_MENU_CONFIRM, true);
                    invalidate();
                    return true;
                }
                if (seqNextPid == -1 && (dist(x, y, seqNextCx, seqNextCy) <= seqNextR * 1.45f || y >= viewH * 0.72f)) {
                    seqNextPid = pid; vibrateBtn(vibeStrength);
                    syncVirtualMode();
                    activity.setVirtualButton(BrcTouchActivity.BTN_MENU_CONFIRM, true);
                    invalidate();
                    return true;
                }
                return false;
            }
            if (!editMode && uiState == BrcTouchActivity.UI_STATE_TITLE) {
                if (action == MotionEvent.ACTION_DOWN) {
                    titlePid = pid;
                    syncVirtualMode();
                    activity.setVirtualButton(BrcTouchActivity.BTN_MENU_CONFIRM, true);
                    activity.setVirtualButton(BrcTouchActivity.BTN_MENU_CONFIRM, false);
                }
                return true;
            }

            if (padToggleRect.contains(x, y)) {
                if (action == MotionEvent.ACTION_DOWN) {
                    if (gamepadAutoHidden && controlsVisible) {
                        gamepadAutoHidden = false;
                    } else {
                        controlsVisible = !controlsVisible;
                        if (!controlsVisible) { editMode = false; releaseAll(); }
                    }
                    syncVirtualMode();
                    updateFpsLoop();
                    invalidate();
                }
                return true;
            }

            if ((editMode || (controlsVisible || uiState == BrcTouchActivity.UI_STATE_MENU)) && editToggleRect.contains(x, y)) {
                if (action == MotionEvent.ACTION_DOWN) {
                    editMode = !editMode;
                    if (editMode) {
                        controlsVisible = true;
                        releaseAll();
                    } else {
                        saveLayout();
                    }
                    syncVirtualMode();
                    updateFpsLoop();
                    invalidate();
                }
                return true;
            }

            if (editMode) {
                if(btnOptRect.contains(x,y)){if(action==MotionEvent.ACTION_DOWN)showBtnOptionsDialog();return true;}
                if (savBtnRect.contains(x, y)) {
                    if (action == MotionEvent.ACTION_DOWN) showSavesDialog();
                    return true;
                }
                if (addBtnRect.contains(x, y)) {
                    if (action == MotionEvent.ACTION_DOWN) showAddDialog();
                    return true;
                }
                if (modeBtnRect.contains(x, y)) {
                    if (action == MotionEvent.ACTION_DOWN) showModeDialog();
                    return true;
                }
                if (resBtnRect.contains(x, y)) {
                    if (action == MotionEvent.ACTION_DOWN) showDisplayDialog();
                    return true;
                }
                if (fpsBtnRect.contains(x, y)) {
                    if (action == MotionEvent.ACTION_DOWN) {
                        showHud = !showHud;if(showHud){updateHudCache(true);uiHandler.removeCallbacks(hudTickRunnable);uiHandler.post(hudTickRunnable);}
                        updateFpsLoop();
                        saveLayout();
                        invalidate();
                    }
                    return true;
                }
                if (camBtnRect.contains(x, y)) {
                    if (action == MotionEvent.ACTION_DOWN) showCamSensDialog();
                    return true;
                }
                if (modBtnRect.contains(x, y)) {
                    if (action == MotionEvent.ACTION_DOWN) showModDialog();
                    return true;
                }
                if (resetBtnRect.contains(x, y)) {
                    if (action == MotionEvent.ACTION_DOWN) showResetDialog();
                    return true;
                }
                if (langBtnRect.contains(x, y)) {
                    if (action == MotionEvent.ACTION_DOWN) {
                        langEn = !langEn;
                        saveLayout();
                        invalidate();
                        Toast.makeText(activity, langEn ? "Language: English" : "Язык: Русский", Toast.LENGTH_SHORT).show();
                    }
                    return true;
                }
                if (action == MotionEvent.ACTION_DOWN) {
                    for (int i = buttons.size() - 1; i >= 0; i--) {
                        Btn b = buttons.get(i);
                        if (dist(x, y, b.cx(viewW), b.cy(viewH)) <= Math.max(b.r(unit)*btnGlobalScale*1.15f, unit * 0.45f)) {
                            editPid = pid;
                            editDraggingBtn = b;
                            editDraggingStick = false;
                            editDownX = x;
                            editDownY = y;
                            editStartNx = b.nx;
                            editStartNy = b.ny;
                            editMoved = false;
                            invalidate();
                            return true;
                        }
                    }
                    if (stickEnabled && dist(x, y, stickCx(), stickCy()) <= stickR() * 1.15f) {
                        editPid = pid;
                        editDraggingStick = true;
                        editDraggingBtn = null;
                        editDownX = x;
                        editDownY = y;
                        editStartNx = stickNx;
                        editStartNy = stickNy;
                        editMoved = false;
                        invalidate();
                        return true;
                    }
                }
                return true;
            }

            if (!isControlsActive()) return false;

            if (stickEnabled && stickPid == -1 && dist(x, y, stickCx(), stickCy()) <= stickR() * 1.35f) {
                stickPid = pid;
                syncVirtualMode();
                updateStick(x, y);
                invalidate();
                return true;
            }

            for (Btn b : buttons) {
                if (b.pid == -1 && dist(x, y, b.cx(viewW), b.cy(viewH)) <= b.r(unit)*btnGlobalScale*1.18f) {
                    b.pid = pid;vibrateBtn(vibeStrength);
                    pressBtn(b, true);
                    invalidate();
                    return true;
                }
            }

            if (camPid == -1) {
                camPid = pid;
                camLastX = x;
                camLastY = y;
                pendingCamDx = 0f;
                pendingCamDy = 0f;
                syncVirtualMode();
                long now = SystemClock.uptimeMillis();
                lastCamMoveMs = now;
                prevCamEventMs = now;
            }
            return true;
        }

        if (action == MotionEvent.ACTION_MOVE) {
            if (editMode && editPid != -1) {
                int eIdx = e.findPointerIndex(editPid);
                if (eIdx >= 0) {
                    float x = e.getX(eIdx);
                    float y = e.getY(eIdx);
                    if (dist(x, y, editDownX, editDownY) > unit * 0.14f) editMoved = true;
                    if (editMoved) {
                        float nx = clamp(editStartNx + (x - editDownX) / viewW, 0.03f, 0.97f);
                        float ny = clamp(editStartNy + (y - editDownY) / viewH, 0.05f, 0.95f);
                        if (editDraggingStick) {
                            stickNx = nx;
                            stickNy = ny;
                            knobX = stickCx();
                            knobY = stickCy();
                        } else if (editDraggingBtn != null) {
                            editDraggingBtn.nx = nx;
                            editDraggingBtn.ny = ny;
                        }
                        invalidate();
                    }
                }
                return true;
            }

            if (!editMode && isInSequenceState()) {
                if (skipPid != -1 && e.findPointerIndex(skipPid) < 0) {
                    skipPid = -1;
                    activity.setVirtualButton(BrcTouchActivity.BTN_MENU_SKIP, false);
                    activity.setVirtualButton(BrcTouchActivity.BTN_MENU_CONFIRM, false);
                    invalidate();
                }
                if (seqNextPid != -1 && e.findPointerIndex(seqNextPid) < 0) {
                    seqNextPid = -1;
                    activity.setVirtualButton(BrcTouchActivity.BTN_MENU_CONFIRM, false);
                    invalidate();
                }
                return skipPid != -1 || seqNextPid != -1;
            }
            if (!editMode && uiState == BrcTouchActivity.UI_STATE_TITLE) return titlePid != -1;
            if (!isControlsActive()) return false;

            if (stickPid != -1) {
                int sIdx = e.findPointerIndex(stickPid);
                if (sIdx >= 0) {
                    updateStick(e.getX(sIdx), e.getY(sIdx));
                    invalidate();
                }
            }

            if (camPid != -1) {
                int cIdx = e.findPointerIndex(camPid);
                if (cIdx >= 0) {
                    float x = e.getX(cIdx);
                    float y = e.getY(cIdx);
                    float dx = x - camLastX;
                    float dy = y - camLastY;
                    camLastX = x;
                    camLastY = y;
                    if (Math.hypot(dx, dy) < unit * 5.0f) {
                        long now = SystemClock.uptimeMillis();
                        boolean useStickCam = (inputMode == MODE_GAMEPAD || (inputMode == MODE_HYBRID && hybridUseStick)) && activity.isBridgeReady();
                        if (useStickCam) {
                            pendingCamDx += dx;
                            pendingCamDy += dy;
                        } else if (activity.isBridgeReady()) {
                            float swipeNorm = (float) (Math.hypot(dx, dy) / Math.max(1f, unit * 0.65f));
                            float accel = 1.0f + Math.min(1.0f, swipeNorm) * Math.max(0f, camBoost - 1.0f);
                            float scale = (34.0f / Math.max(1f, unit)) * camSens * accel;
                            float outX = dx * scale;
                            float outY = (camInvertY ? dy : -dy) * scale;
                            activity.addCameraDelta(outX, outY);
                        }
                        lastCamMoveMs = now;
                        prevCamEventMs = now;
                    }
                }
            }
            boolean swept = false;
            for (Btn b : buttons) {
                if (b.pid != -1 && e.findPointerIndex(b.pid) < 0) {
                    b.pid = -1;
                    pressBtn(b, false);
                    swept = true;
                }
            }
            if (swept) invalidate();
            return true;
        }

        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP) {
            if (editMode && pid == editPid) {
                boolean wasTap = !editMoved;
                Btn tappedBtn = editDraggingBtn;
                boolean tappedStick = editDraggingStick;
                editPid = -1;
                editDraggingBtn = null;
                editDraggingStick = false;
                if (wasTap) {
                    if (tappedBtn != null) showEditButtonDialog(tappedBtn);
                    else if (tappedStick) showEditStickDialog();
                } else {
                    saveLayout();
                }
                invalidate();
                return true;
            }

            boolean handled = false;
            boolean isLastUp = (action == MotionEvent.ACTION_UP || e.getPointerCount() <= 1);
            if (skipPid != -1 && (pid == skipPid || isLastUp || e.findPointerIndex(skipPid) < 0)) {
                skipPid = -1;
                activity.setVirtualButton(BrcTouchActivity.BTN_MENU_SKIP, false);
                if (seqNextPid == -1) activity.setVirtualButton(BrcTouchActivity.BTN_MENU_CONFIRM, false);
                invalidate();
                return true;
            }
            if (seqNextPid != -1 && (pid == seqNextPid || isLastUp || e.findPointerIndex(seqNextPid) < 0)) {
                seqNextPid = -1;
                if (skipPid == -1) activity.setVirtualButton(BrcTouchActivity.BTN_MENU_CONFIRM, false);
                invalidate();
                return true;
            }
            if (!editMode && isInSequenceState()) return false;
            if (titlePid != -1 && (pid == titlePid || isLastUp)) {
                titlePid = -1;
                return true;
            }
            if (pid == camPid || isLastUp) {
                if (camPid != -1) {
                    camPid = -1;
                    smoothCamX = 0f;
                    smoothCamY = 0f;
                    setAnalogCamera(0f, 0f);
                    handled = true;
                }
            }
            if (pid == stickPid || (isLastUp && stickPid != -1)) {
                stickPid = -1;
                resetStick();
                handled = true;
            }
            for (Btn b : buttons) {
                if (b.pid != -1 && (b.pid == pid || isLastUp || e.findPointerIndex(b.pid) < 0)) {
                    b.pid = -1;
                    pressBtn(b, false);
                    handled = true;
                }
            }
            if (handled) invalidate();
            return handled || isControlsActive();
        }

        if (action == MotionEvent.ACTION_CANCEL) {
            editPid = -1;
            editDraggingBtn = null;
            editDraggingStick = false;
            camPid = -1;
            uiHandler.removeCallbacks(camStopRunnable);
            releaseAll();
            return true;
        }

        return false;
    }

    private void showCharacterSkinDialog() {
        final String[] charNames = new String[] {
            tr("Не менять", "Do not change"),
            "0: Vinyl (girl1)", "1: Frank", "2: Coil (ringdude)", "3: Red (metalHead)",
            "4: Tryce (blockGuy)", "5: Bel (spaceGirl)", "6: Rave / Rietveld (angel)", "7: Mesh (eightBall)",
            "8: Dummy", "9: DJ Cyber (dj)", "10: Eclipse (medusa)", "11: Dot Exe (boarder)",
            "12: Faux (headMan)", "13: Flesh Prince (prince)", "14: Jetpack Boss", "15: Felix (legendFace)",
            "16: Oldhead", "17: Base (robot)", "18: Jay (skate)", "19: Solace (wideKid)",
            "20: Futurism", "21: Rise (pufferGirl)", "22: Shine (bunGirl)", "23: Faux No-Jetpack",
            "24: EightBall Boss", "25: Red Felix (Legend)"
        };
        final String[] outfitNames = new String[] {
            tr("Костюм 1 (Стандарт)", "Outfit 1 (Default)"), tr("Костюм 2", "Outfit 2"), tr("Костюм 3", "Outfit 3"), tr("Костюм 4", "Outfit 4")
        };
        final String[] styleNames = new String[] {
            tr("Не менять стиль", "Do not change style"), tr("0: Пешком", "0: On Foot"), tr("1: BMX", "1: BMX"), tr("2: Скейтборд", "2: Skateboard"), tr("3: Ролики", "3: Inline Skates"), tr("4: Спец-скейт", "4: Special Skate")
        };
        final String[] bindCharNames = new String[26];
        for (int i = 0; i < 26; i++) bindCharNames[i] = charNames[i + 1];

        ScrollView sv = new ScrollView(activity);
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (unit * 0.28f);
        layout.setPadding(pad, pad, pad, pad);
        sv.addView(layout);

        TextView tSk = new TextView(activity);
        tSk.setText(tr("CrewBoom 3D скины (.cbb / .zip):", "CrewBoom 3D Skins (.cbb / .zip):"));
        tSk.setTextColor(0xFF9CDCFE);
        layout.addView(tSk);

        LinearLayout topBtns = new LinearLayout(activity);
        topBtns.setOrientation(LinearLayout.HORIZONTAL);
        Button impSkinBtn = new Button(activity);
        impSkinBtn.setText(tr("+ Импорт (.cbb/.zip)", "+ Import (.cbb/.zip)"));
        impSkinBtn.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        impSkinBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { activity.launchSkinImport(); }
        });
        topBtns.addView(impSkinBtn);

        Button rstSkinBtn = new Button(activity);
        rstSkinBtn.setText(tr("Сброс скина", "Reset Skin"));
        rstSkinBtn.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        rstSkinBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { activity.clearCustomSkin(); }
        });
        topBtns.addView(rstSkinBtn);
        layout.addView(topBtns);

        final AlertDialog[] skinDlgRef = new AlertDialog[1];
        final List<BrcTouchActivity.SkinItem> skins = activity.listSkinItems();
        if (skins.isEmpty()) {
            TextView emptyTv = new TextView(activity);
            emptyTv.setText(tr("Нет импортированных CrewBoom-скинов. Нажмите «+ Импорт (.cbb/.zip)».", "No CrewBoom skins imported. Tap \"+ Import (.cbb/.zip)\"."));
            emptyTv.setTextColor(0xFFAAAAAA);
            emptyTv.setPadding(0, pad / 2, 0, pad / 2);
            layout.addView(emptyTv);
        } else {
            for (int i = 0; i < skins.size(); i++) {
                final BrcTouchActivity.SkinItem si = skins.get(i);
                LinearLayout card = new LinearLayout(activity);
                card.setOrientation(LinearLayout.VERTICAL);
                card.setBackgroundColor(0xFF1F242D);
                int cpad = Math.max(8, pad / 2);
                card.setPadding(cpad, cpad, cpad, cpad);
                LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                clp.setMargins(0, cpad / 2, 0, cpad / 2);
                card.setLayoutParams(clp);

                TextView titleTv = new TextView(activity);
                titleTv.setText(si.label);
                titleTv.setTextColor(0xFFFFFFFF);
                card.addView(titleTv);

                TextView bLbl = new TextView(activity);
                bLbl.setText(tr("Заменяет персонажа в игре (авто-свап при переключении):", "Replaces in-game character (auto-swap on switch):"));
                bLbl.setTextColor(0xFF9CDCFE);
                card.addView(bLbl);

                final Spinner bindSpin = new Spinner(activity);
                bindSpin.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_spinner_dropdown_item, bindCharNames));
                int initChar = (si.targetChar >= 0 && si.targetChar < 26) ? si.targetChar : 3;
                bindSpin.setSelection(initChar, false);
                bindSpin.setOnItemSelectedListener(new android.widget.AdapterView.OnItemSelectedListener() {
                    @Override public void onItemSelected(android.widget.AdapterView<?> p, View v, int pos, long id) {
                        if (pos != si.targetChar) activity.setSkinTargetChar(si, pos);
                    }
                    @Override public void onNothingSelected(android.widget.AdapterView<?> p) { }
                });
                card.addView(bindSpin);

                LinearLayout rowBtns = new LinearLayout(activity);
                rowBtns.setOrientation(LinearLayout.HORIZONTAL);
                Button actBtn = new Button(activity);
                actBtn.setText(tr("Активировать: ", "Activate: ") + si.label);
                actBtn.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
                actBtn.setOnClickListener(new View.OnClickListener() {
                    @Override public void onClick(View v) {
                        si.targetChar = bindSpin.getSelectedItemPosition();
                        activity.setSkinTargetChar(si, si.targetChar);
                        activity.activateSkinItem(si);
                    }
                });
                rowBtns.addView(actBtn);

                Button delBtn = new Button(activity);
                delBtn.setText("X");
                delBtn.setOnClickListener(new View.OnClickListener() {
                    @Override public void onClick(View v) {
                        activity.deleteSkinItem(si);
                        Toast.makeText(activity, tr("Удалён: ", "Deleted: ") + si.label, Toast.LENGTH_SHORT).show();
                        if (skinDlgRef[0] != null) skinDlgRef[0].dismiss();
                        showCharacterSkinDialog();
                    }
                });
                rowBtns.addView(delBtn);
                card.addView(rowBtns);
                layout.addView(card);
            }
        }

        TextView tChar = new TextView(activity);
        tChar.setText(tr("\nБыстрая смена персонажа / стиля вручную:", "\nQuick manual character / style switch:"));
        tChar.setTextColor(0xFFFFFFFF);
        layout.addView(tChar);
        final Spinner charSpin = new Spinner(activity);
        charSpin.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_spinner_dropdown_item, charNames));
        layout.addView(charSpin);

        TextView tOut = new TextView(activity);
        tOut.setText(tr("Костюм:", "Outfit:"));
        tOut.setTextColor(0xFFFFFFFF);
        layout.addView(tOut);
        final Spinner outfitSpin = new Spinner(activity);
        outfitSpin.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_spinner_dropdown_item, outfitNames));
        layout.addView(outfitSpin);

        TextView tSty = new TextView(activity);
        tSty.setText(tr("Стиль передвижения:", "Movement style:"));
        tSty.setTextColor(0xFFFFFFFF);
        layout.addView(tSty);
        final Spinner styleSpin = new Spinner(activity);
        styleSpin.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_spinner_dropdown_item, styleNames));
        layout.addView(styleSpin);

        Button applyCharBtn = new Button(activity);
        applyCharBtn.setText(tr("Применить персонажа / стиль", "Apply Character / Style"));
        applyCharBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) {
                int cId = charSpin.getSelectedItemPosition() - 1;
                int oId = outfitSpin.getSelectedItemPosition();
                int sId = styleSpin.getSelectedItemPosition() - 1;
                activity.setPlayerLook(cId, oId, sId);
            }
        });
        layout.addView(applyCharBtn);

        skinDlgRef[0] = new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(tr("Персонажи и CrewBoom Скины", "Characters & CrewBoom Skins"))
            .setView(sv)
            .setNegativeButton(tr("Закрыть", "Close"), null)
            .create();
        skinDlgRef[0].show();
    }
    private void showModDialog() {
        ScrollView sv = new ScrollView(activity);
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (unit * 0.28f);
        layout.setPadding(pad, pad, pad, pad);
        sv.addView(layout);

        Button musicBtn = new Button(activity);
        int mCount = activity.listCustomMusicFiles().size();
        musicBtn.setText(tr("Своя музыка (.mp3 / .ogg / .wav) [", "Custom Music (.mp3 / .ogg / .wav) [") + mCount + "]");
        musicBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { showMusicModsDialog(); }
        });
        layout.addView(musicBtn);

        Button bundlesBtn = new Button(activity);
        int pCount = activity.loadModRegistry().size();
        bundlesBtn.setText(tr("Моды ассетов и плагины (.zip / Bundle / .so) [", "Asset Mods & Plugins (.zip / Bundle / .so) [") + pCount + "]");
        bundlesBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { showBundleModsDialog(); }
        });
        layout.addView(bundlesBtn);

        Button skinsBtn = new Button(activity);
        int sCount = activity.listSkinItems().size();
        skinsBtn.setText(tr("Персонажи, стили и скины (.cbb / 3D / PNG) [", "Characters, Styles & Skins (.cbb / 3D / PNG) [") + sCount + "]");
        skinsBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { showCharacterSkinDialog(); }
        });
        layout.addView(skinsBtn);

        TextView hdr = new TextView(activity);
        hdr.setText(tr("\nЖивые моды (без перезапуска):", "\nLive Mods (no restart needed):"));
        hdr.setTextColor(0xFF9CDCFE);
        layout.addView(hdr);

        final int initFovProg = (modFov >= 50f) ? clampInt(Math.round(modFov) - 49, 1, 71) : 0;
        final TextView fovTv = new TextView(activity);
        fovTv.setText(tr("FOV камеры: ", "Camera FOV: ") + (initFovProg == 0 ? tr("Стандарт", "Default") : (49 + initFovProg) + "\u00B0"));
        fovTv.setTextColor(0xFFFFFFFF);
        layout.addView(fovTv);

        final SeekBar fovSeek = new SeekBar(activity);
        fovSeek.setMax(71);
        fovSeek.setProgress(initFovProg);
        fovSeek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean u) {
                fovTv.setText(tr("FOV камеры: ", "Camera FOV: ") + (p == 0 ? tr("Стандарт", "Default") : (49 + p) + "\u00B0"));
            }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(fovSeek);

        final int initSpdProg = clampInt(Math.round((modSpeedMult - 1.0f) * 100f), 0, 150);
        final TextView spdTv = new TextView(activity);
        spdTv.setText(String.format(Locale.US, tr("Скорость движения: %.2fx", "Move Speed: %.2fx"), 1.0f + initSpdProg / 100f));
        spdTv.setTextColor(0xFFFFFFFF);
        layout.addView(spdTv);

        final SeekBar spdSeek = new SeekBar(activity);
        spdSeek.setMax(150);
        spdSeek.setProgress(initSpdProg);
        spdSeek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean u) {
                spdTv.setText(String.format(Locale.US, tr("Скорость движения: %.2fx", "Move Speed: %.2fx"), 1.0f + p / 100f));
            }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(spdSeek);

        final int initJmpProg = clampInt(Math.round((modJumpMult - 1.0f) * 100f), 0, 100);
        final TextView jmpTv = new TextView(activity);
        jmpTv.setText(String.format(Locale.US, tr("Высота прыжка: %.2fx", "Jump Height: %.2fx"), 1.0f + initJmpProg / 100f));
        jmpTv.setTextColor(0xFFFFFFFF);
        layout.addView(jmpTv);

        final SeekBar jmpSeek = new SeekBar(activity);
        jmpSeek.setMax(100);
        jmpSeek.setProgress(initJmpProg);
        jmpSeek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean u) {
                jmpTv.setText(String.format(Locale.US, tr("Высота прыжка: %.2fx", "Jump Height: %.2fx"), 1.0f + p / 100f));
            }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(jmpSeek);

        final CheckBox boostBox = new CheckBox(activity);
        boostBox.setText(tr("Бесконечный буст", "Infinite Boost"));
        boostBox.setTextColor(0xFFFFFFFF);
        boostBox.setChecked(modInfBoost);
        layout.addView(boostBox);

        final CheckBox policeBox = new CheckBox(activity);
        policeBox.setText(tr("Отключить полицию (No Police)", "Disable Police (No Police)"));
        policeBox.setTextColor(0xFFFFFFFF);
        policeBox.setChecked(modNoPolice);
        layout.addView(policeBox);

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(tr("Моды (MOD)", "Mods (MOD)"))
            .setView(sv)
            .setPositiveButton(tr("Применить", "Apply"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    int fp = fovSeek.getProgress();
                    modFov = (fp == 0) ? 0f : (49f + fp);
                    modSpeedMult = 1.0f + spdSeek.getProgress() / 100f;
                    modJumpMult = 1.0f + jmpSeek.getProgress() / 100f;
                    modInfBoost = boostBox.isChecked();
                    modNoPolice = policeBox.isChecked();
                    activity.applyModConfig(modFov, modInfBoost, modSpeedMult, modJumpMult, modNoPolice);
                    modConfigPushed = true;
                    saveLayout();
                    invalidate();
                }
            })
            .setNeutralButton(tr("Сбросить всё", "Reset All"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    modFov = 0f;
                    modSpeedMult = 1.0f;
                    modJumpMult = 1.0f;
                    modInfBoost = false;
                    modNoPolice = false;
                    activity.applyModConfig(0f, false, 1.0f, 1.0f, false);
                    modConfigPushed = true;
                    saveLayout();
                    invalidate();
                }
            })
            .setNegativeButton(tr("Закрыть", "Close"), null)
            .show();
    }

    private void showMusicModsDialog() {
        final List<File> tracks = activity.listCustomMusicFiles();
        ScrollView sv = new ScrollView(activity);
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (unit * 0.28f);
        layout.setPadding(pad, pad, pad, pad);
        sv.addView(layout);

        String curTitle = activity.getCurrentMusicTitle();
        final TextView info = new TextView(activity);
        info.setText(
            (curTitle != null && !curTitle.isEmpty()
                ? tr("Сейчас играет: ", "Now playing: ") + curTitle + "\n"
                : "")
            + tr("Нажмите на трек для запуска (.mp3 / .ogg / .wav). Музыка игры сама уступит место.",
                 "Tap a track to play (.mp3 / .ogg / .wav). Game music pauses automatically.")
        );
        info.setTextColor(0xFFD0D7DE);
        layout.addView(info);

        LinearLayout navRow = new LinearLayout(activity);
        navRow.setOrientation(LinearLayout.HORIZONTAL);
        Button prevBtn = new Button(activity);
        prevBtn.setText(tr("\u23EE Пред. трек", "\u23EE Prev Track"));
        prevBtn.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        prevBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { activity.prevMusicTrack(); }
        });
        navRow.addView(prevBtn);

        Button nextBtn = new Button(activity);
        nextBtn.setText(tr("След. трек \u23ED", "Next Track \u23ED"));
        nextBtn.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        nextBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { activity.skipMusicTrack(); }
        });
        navRow.addView(nextBtn);
        layout.addView(navRow);

        if (!tracks.isEmpty()) {
            Button playAllBtn = new Button(activity);
            playAllBtn.setText(tr("\u25B6 Играть все свои (без музыки игры)", "\u25B6 Play All Custom (Custom Only)"));
            playAllBtn.setOnClickListener(new View.OnClickListener() {
                @Override public void onClick(View v) {
                    activity.playAllCustomMusic(tracks, true);
                    Toast.makeText(activity, tr("Загружен свой плейлист: ", "Custom playlist queued: ") + tracks.size(), Toast.LENGTH_SHORT).show();
                }
            });
            layout.addView(playAllBtn);
        }

        final AlertDialog dlg = new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(tr("Своя музыка (", "Custom Music (") + tracks.size() + ")")
            .setView(sv)
            .setPositiveButton(tr("Добавить трек", "Add Track"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) { activity.launchMusicImport(); }
            })
            .setNegativeButton(tr("Назад", "Back"), null)
            .create();

        for (final File f : tracks) {
            LinearLayout row = new LinearLayout(activity);
            row.setOrientation(LinearLayout.HORIZONTAL);
            Button playBtn = new Button(activity);
            playBtn.setText("\u25B6 " + f.getName());
            playBtn.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
            playBtn.setOnClickListener(new View.OnClickListener() {
                @Override public void onClick(View v) {
                    activity.queueCustomMusicFile(f, true);
                    Toast.makeText(activity, tr("Трек отправлен в плеер", "Track queued to player"), Toast.LENGTH_SHORT).show();
                }
            });
            Button delBtn = new Button(activity);
            delBtn.setText("X");
            delBtn.setOnClickListener(new View.OnClickListener() {
                @Override public void onClick(View v) {
                    f.delete();
                    dlg.dismiss();
                    showMusicModsDialog();
                }
            });
            row.addView(playBtn);
            row.addView(delBtn);
            layout.addView(row);
        }

        if (tracks.isEmpty()) {
            TextView empty = new TextView(activity);
            empty.setText(tr("\nСписок пуст. Нажмите «Добавить трек» ниже.", "\nList is empty. Tap \"Add Track\" below."));
            empty.setTextColor(0xFF9CDCFE);
            layout.addView(empty);
        }
        dlg.show();
    }

    private void showBundleModsDialog() {
        List<BrcTouchActivity.ModEntry> packs = activity.loadModRegistry();
        ScrollView sv = new ScrollView(activity);
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (unit * 0.28f);
        layout.setPadding(pad, pad, pad, pad);
        sv.addView(layout);

        TextView info = new TextView(activity);
        info.setText(tr("Путь данных: ", "Data path: ") + activity.resolvePersistentRoot().getAbsolutePath()
            + "/Assets\n\n"
            + tr("Поддерживаются: Android AssetBundle замены (char_*, текстуры, шейдеры), .zip и ARM64 .so плагины.\n"
                 + "ПК-моды (.cbb / .dll) без портирования под Android IL2CPP не работают.\n",
                 "Supported: Android AssetBundle replacements (char_*, textures, shaders), .zip and ARM64 .so plugins.\n"
                 + "PC .dll mods without Android IL2CPP porting are not supported.\n"));
        info.setTextColor(0xFFD0D7DE);
        layout.addView(info);

        final AlertDialog dlg = new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(tr("Моды ассетов и .so (", "Asset Mods & .so (") + packs.size() + ")")
            .setView(sv)
            .setPositiveButton(tr("Импорт (.zip / Bundle / .so)", "Import (.zip / Bundle / .so)"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) { activity.launchModImport(); }
            })
            .setNeutralButton(tr("Перезапустить игру", "Restart Game"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) { activity.restartGame(); }
            })
            .setNegativeButton(tr("Назад", "Back"), null)
            .create();

        for (final BrcTouchActivity.ModEntry p : packs) {
            LinearLayout row = new LinearLayout(activity);
            row.setOrientation(LinearLayout.HORIZONTAL);
            CheckBox cb = new CheckBox(activity);
            cb.setText(p.name + " [" + p.type + ", " + p.files.size() + "]");
            cb.setTextColor(0xFFFFFFFF);
            cb.setChecked(p.enabled);
            cb.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
            cb.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
                @Override public void onCheckedChanged(CompoundButton bv, boolean checked) {
                    activity.setModEnabled(p.id, checked);
                    Toast.makeText(activity, tr("Перезапустите игру для применения ассетов", "Restart the game to apply assets"), Toast.LENGTH_SHORT).show();
                }
            });
            Button delBtn = new Button(activity);
            delBtn.setText("X");
            delBtn.setOnClickListener(new View.OnClickListener() {
                @Override public void onClick(View v) {
                    activity.deleteMod(p.id);
                    dlg.dismiss();
                    showBundleModsDialog();
                }
            });
            row.addView(cb);
            row.addView(delBtn);
            layout.addView(row);
        }

        if (packs.isEmpty()) {
            TextView empty = new TextView(activity);
            empty.setText(tr("Моды ещё не установлены.", "No mods installed yet."));
            empty.setTextColor(0xFF9CDCFE);
            layout.addView(empty);
        }
        dlg.show();
    }

    private void showSavesDialog() {
        List<File> files = activity.listSaveFiles();
        File dir = activity.resolveSaveDataDir();
        StringBuilder sb = new StringBuilder();
        sb.append(tr("Папка: ", "Folder: ")).append(dir.getAbsolutePath()).append("\n\n");
        if (files.isEmpty()) {
            sb.append(tr("Файлы сохранений не найдены.", "No save files found."));
        } else {
            sb.append(tr("Найдено файлов (", "Files found (")).append(files.size()).append("):\n");
            for (File f : files) {
                sb.append("• ").append(f.getName())
                  .append(" (").append(Math.max(1L, f.length() / 1024L)).append(tr(" КБ)\n", " KB)\n"));
            }
        }
        sb.append(tr("\nПоддерживается импорт: brc-saves-*.zip, rushfuture_save_*.zip (Dallas), 100% сейвы с ПК (.zip / .brp).", "\nSupported imports: brc-saves-*.zip, rushfuture_save_*.zip (Dallas), 100% PC saves (.zip / .brp)."));

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(tr("Менеджер сейвов (SAV)", "Save Manager (SAV)"))
            .setMessage(sb.toString())
            .setPositiveButton(tr("Экспорт в ZIP", "Export to ZIP"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    activity.launchSaveExport();
                }
            })
            .setNeutralButton(tr("Импорт (ZIP / BRP)", "Import (ZIP / BRP)"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    activity.launchSaveImport();
                }
            })
            .setNegativeButton(tr("Закрыть", "Close"), null)
            .show();
    }

    void reapplyDisplaySettings() {
        if (viewW > 0 && viewH > 0 && (aspectIdx != 0 || renderScalePct < 100 || stretchDisplay)) {
            activity.applyDisplayMode(viewW, viewH, aspectIdx, renderScalePct, stretchDisplay);
        }
        if (gfxTargetFps != 0) {
            activity.applyDisplayRefreshRate(gfxTargetFps);
        }
    }

    private void pushGraphicsConfig() {
        activity.applyGraphicsConfig(
            gfxTargetFps, gfxVsync, gfxMsaa, gfxShadows, gfxShadowRes, gfxShadowCasc,
            gfxShadowDist, gfxLodBias, gfxAniso, gfxMaxQueued, gfxPostProcess, gfxDynBones, gfxFarClip
        );
        activity.applyDisplayRefreshRate(gfxTargetFps);
    }

    private int indexOfInt(int[] arr, int val) {
        for (int i = 0; i < arr.length; i++) if (arr[i] == val) return i;
        return 0;
    }

    private int indexOfFloat(float[] arr, float val) {
        for (int i = 0; i < arr.length; i++) if (Math.abs(arr[i] - val) < 0.02f) return i;
        return 0;
    }

    private TextView addDlgHeader(LinearLayout parent, String text, int pad) {
        TextView tv = new TextView(activity);
        tv.setText(text);
        tv.setTextColor(0xFF9CDCFE);
        tv.setPadding(0, pad / 2, 0, pad / 6);
        parent.addView(tv);
        return tv;
    }

    private Spinner addDlgSpinner(LinearLayout parent, String label, String[] items, int selIdx, int pad) {
        TextView tv = new TextView(activity);
        tv.setText(label);
        tv.setTextColor(0xFFFFFFFF);
        tv.setPadding(0, pad / 3, 0, 0);
        parent.addView(tv);
        Spinner sp = new Spinner(activity);
        sp.setAdapter(new ArrayAdapter<String>(activity, android.R.layout.simple_spinner_dropdown_item, items));
        sp.setSelection(clampInt(selIdx, 0, items.length - 1));
        parent.addView(sp);
        return sp;
    }

    private void showDisplayDialog() {
        final int pad = Math.round(unit * 0.24f);
        ScrollView sv = new ScrollView(activity);
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setPadding(pad, pad, pad, pad);
        sv.addView(layout);

        String activeGfx = activity.getGraphicsInfo();
        TextView infoTv = new TextView(activity);
        infoTv.setText(tr("Активный рендер: ", "Active Renderer: ") + (activeGfx.isEmpty() ? tr("загрузка...", "loading...") : activeGfx));
        infoTv.setTextColor(0xFF55FF88);
        layout.addView(infoTv);

        addDlgHeader(layout, tr("Быстрый пресет оптимизации", "Quick Optimization Preset"), pad);
        LinearLayout presetRow = new LinearLayout(activity);
        presetRow.setOrientation(LinearLayout.HORIZONTAL);
        Button pFastBtn = new Button(activity);
        pFastBtn.setText(tr("Макс. FPS", "Max FPS"));
        pFastBtn.setAllCaps(false);
        Button pBalBtn = new Button(activity);
        pBalBtn.setText(tr("Баланс", "Balanced"));
        pBalBtn.setAllCaps(false);
        Button pMaxBtn = new Button(activity);
        pMaxBtn.setText(tr("Макс. граф.", "Ultra"));
        pMaxBtn.setAllCaps(false);
        LinearLayout.LayoutParams blp = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        presetRow.addView(pFastBtn, blp);
        presetRow.addView(pBalBtn, blp);
        presetRow.addView(pMaxBtn, blp);
        layout.addView(presetRow);

        addDlgHeader(layout, tr("1. Экран и разрешение", "1. Display & Resolution"), pad);
        final Spinner aspectSpinner = addDlgSpinner(layout, tr("Соотношение сторон (Aspect Ratio)", "Aspect Ratio"),
            aspectLabels(), clampInt(aspectIdx, 0, ASPECT_COUNT - 1), pad);
        final Spinner scaleSpinner = addDlgSpinner(layout, tr("Разрешение рендера (буст FPS)", "Render Scale (FPS Boost)"),
            scaleLabels(), indexOfInt(SCALE_VALUES, renderScalePct), pad);

        final CheckBox stretchBox = new CheckBox(activity);
        stretchBox.setText(tr("Растянуть на весь экран (Stretch)", "Stretch to Fullscreen"));
        stretchBox.setTextColor(0xFFFFFFFF);
        stretchBox.setChecked(stretchDisplay);
        layout.addView(stretchBox);

        final TextView previewTv = new TextView(activity);
        previewTv.setTextColor(0xFF9CDCFE);
        layout.addView(previewTv);

        addDlgHeader(layout, tr("2. Движок и кадровый ритм", "2. Renderer & Frame Pacing"), pad);
        final String[] rendLabels = langEn
            ? new String[] { "Auto (Vulkan default)", "Force Vulkan", "Force OpenGL ES 3" }
            : new String[] { "Авто (Vulkan по умолч.)", "Принудительно Vulkan", "Принудительно OpenGL ES 3" };
        final Spinner rendSpinner = addDlgSpinner(layout, tr("Графический API (нужен перезапуск)", "Graphics API (Requires Restart)"),
            rendLabels, clampInt(gfxRenderer, 0, 2), pad);

        final int[] fpsVals = { 0, 30, 45, 60, 90, 120, -1 };
        final String[] fpsLabels = langEn
            ? new String[] { "Game Default", "30 FPS (Battery)", "45 FPS", "60 FPS", "90 FPS", "120 FPS", "Uncapped (144+)" }
            : new String[] { "Как в игре", "30 FPS (Экономия)", "45 FPS", "60 FPS", "90 FPS", "120 FPS", "Без лимита (144+)" };
        final Spinner fpsSpinner = addDlgSpinner(layout, tr("Лимит FPS (Target FPS)", "Target FPS Limit"),
            fpsLabels, indexOfInt(fpsVals, gfxTargetFps), pad);

        final int[] vsyncVals = { -1, 0, 1, 2 };
        final String[] vsyncLabels = langEn
            ? new String[] { "Game Default", "Off (Low latency / Peak FPS)", "Every VBlank (1:1)", "Half Refresh (1:2)" }
            : new String[] { "Как в игре", "Выкл (Меньше лаг / Выше FPS)", "Вкл (1:1 без разрывов)", "Половина (1:2)" };
        final Spinner vsyncSpinner = addDlgSpinner(layout, tr("Вертикальная синхронизация (VSync)", "VSync"),
            vsyncLabels, indexOfInt(vsyncVals, gfxVsync), pad);

        final int[] queuedVals = { -1, 1, 2, 3 };
        final String[] queuedLabels = langEn
            ? new String[] { "Game Default (2)", "1 Frame (Min Input Lag)", "2 Frames (Balanced)", "3 Frames (Smoother)" }
            : new String[] { "Как в игре (2)", "1 кадр (Мин. инпут-лаг)", "2 кадра (Баланс)", "3 кадра (Плавнее)" };
        final Spinner queuedSpinner = addDlgSpinner(layout, tr("Очередь кадров GPU (maxQueuedFrames)", "GPU Frame Queue"),
            queuedLabels, indexOfInt(queuedVals, gfxMaxQueued), pad);

        addDlgHeader(layout, tr("3. Графика и оптимизация GPU/CPU", "3. Graphics & Optimization"), pad);
        final int[] ppVals = { 0, 1, 2 };
        final String[] ppLabels = langEn
            ? new String[] { "Full (Game Default)", "No PP Antialiasing (+FPS)", "Off (Max FPS — No Bloom/AO)" }
            : new String[] { "Полная (Как в игре)", "Без PP-сглаживания (+FPS)", "Выкл. полностью (Макс. FPS)" };
        final Spinner ppSpinner = addDlgSpinner(layout, tr("Пост-обработка (Post-Processing)", "Post-Processing"),
            ppLabels, indexOfInt(ppVals, gfxPostProcess), pad);

        final int[] msaaVals = { -1, 0, 2, 4 };
        final String[] msaaLabels = langEn
            ? new String[] { "Game Default", "Off (0x — +FPS & Cooler)", "2x MSAA", "4x MSAA" }
            : new String[] { "Как в игре", "Выкл (0x — +FPS и холоднее)", "2x MSAA", "4x MSAA" };
        final Spinner msaaSpinner = addDlgSpinner(layout, tr("Сглаживание MSAA", "MSAA Anti-Aliasing"),
            msaaLabels, indexOfInt(msaaVals, gfxMsaa), pad);

        final int[] shVals = { -1, 0, 1, 2 };
        final String[] shLabels = langEn
            ? new String[] { "Game Default", "Off (+Max FPS)", "Hard Shadows (Faster)", "Soft Shadows (All)" }
            : new String[] { "Как в игре", "Выкл (Макс. FPS)", "Жёсткие (Hard — быстрее)", "Мягкие (All)" };
        final Spinner shSpinner = addDlgSpinner(layout, tr("Тени", "Shadows"),
            shLabels, indexOfInt(shVals, gfxShadows), pad);

        final int[] shResVals = { -1, 0, 1, 2, 3 };
        final String[] shResLabels = langEn
            ? new String[] { "Game Default", "Low", "Medium", "High", "Very High (4K)" }
            : new String[] { "Как в игре", "Низкое", "Среднее", "Высокое", "Очень высокое (4K)" };
        final Spinner shResSpinner = addDlgSpinner(layout, tr("Разрешение теней", "Shadow Resolution"),
            shResLabels, indexOfInt(shResVals, gfxShadowRes), pad);

        final int[] casVals = { -1, 1, 2, 4 };
        final String[] casLabels = langEn
            ? new String[] { "Game Default", "1 Cascade (Fastest)", "2 Cascades", "4 Cascades" }
            : new String[] { "Как в игре", "1 каскад (Быстрее)", "2 каскада", "4 каскада" };
        final Spinner casSpinner = addDlgSpinner(layout, tr("Каскады теней", "Shadow Cascades"),
            casLabels, indexOfInt(casVals, gfxShadowCasc), pad);

        final float[] shDistVals = { 0f, 12f, 20f, 30f, 50f };
        final String[] shDistLabels = langEn
            ? new String[] { "Game Default", "12 m (Fast)", "20 m", "30 m", "50 m (Far)" }
            : new String[] { "Как в игре", "12 м (Быстро)", "20 м", "30 м", "50 м (Далеко)" };
        final Spinner shDistSpinner = addDlgSpinner(layout, tr("Дальность теней", "Shadow Distance"),
            shDistLabels, indexOfFloat(shDistVals, gfxShadowDist), pad);

        final float[] lodVals = { 0f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f };
        final String[] lodLabels = langEn
            ? new String[] { "Game Default", "0.5x (Ultra FPS)", "0.75x (Optimized)", "1.0x (Standard)", "1.5x", "2.0x (Max Detail)" }
            : new String[] { "Как в игре", "0.5x (Ультра FPS)", "0.75x (Оптим.)", "1.0x (Стандарт)", "1.5x", "2.0x (Макс. детали)" };
        final Spinner lodSpinner = addDlgSpinner(layout, tr("Дальность детализации (LOD Bias)", "LOD Detail Distance"),
            lodLabels, indexOfFloat(lodVals, gfxLodBias), pad);

        final float[] farVals = { 0f, 120f, 200f, 350f, 600f };
        final String[] farLabels = langEn
            ? new String[] { "Game Default", "120 m (City FPS)", "200 m (Balanced)", "350 m", "600 m" }
            : new String[] { "Как в игре", "120 м (+FPS в городе)", "200 м (Баланс)", "350 м", "600 м" };
        final Spinner farSpinner = addDlgSpinner(layout, tr("Дальность камеры (Far Clip)", "Camera View Distance"),
            farLabels, indexOfFloat(farVals, gfxFarClip), pad);

        final int[] anisoVals = { -1, 0, 1, 2 };
        final String[] anisoLabels = langEn
            ? new String[] { "Game Default", "Off (Faster)", "Per Texture", "Force Enable" }
            : new String[] { "Как в игре", "Выкл (Быстрее)", "По текстурам", "Принудительно" };
        final Spinner anisoSpinner = addDlgSpinner(layout, tr("Анизотропная фильтрация", "Anisotropic Filtering"),
            anisoLabels, indexOfInt(anisoVals, gfxAniso), pad);

        final CheckBox dynBoneBox = new CheckBox(activity);
        dynBoneBox.setText(tr("Откл. физику одежды/волос (+CPU FPS)", "Disable Cloth/Hair Physics (+CPU FPS)"));
        dynBoneBox.setTextColor(0xFFFFFFFF);
        dynBoneBox.setChecked(gfxDynBones != 0);
        layout.addView(dynBoneBox);

        final Runnable updatePreview = new Runnable() {
            @Override public void run() {
                int a = aspectSpinner.getSelectedItemPosition();
                int s = SCALE_VALUES[scaleSpinner.getSelectedItemPosition()];
                boolean st = stretchBox.isChecked();
                int[] dims = BrcTouchActivity.computeDisplayDims(viewW, viewH, a, s);
                String onScreen = (a == 0 || st) ? (viewW + "x" + viewH + tr(" (растянуто)", " (stretched)")) : (dims[0] + "x" + dims[1]);
                previewTv.setText(tr("Рендер: ", "Render: ") + dims[2] + "x" + dims[3] + tr(" | На экране: ", " | Screen: ") + onScreen);
            }
        };
        updatePreview.run();

        pFastBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View vw) {
                scaleSpinner.setSelection(indexOfInt(SCALE_VALUES, 75));
                vsyncSpinner.setSelection(1);
                queuedSpinner.setSelection(1);
                ppSpinner.setSelection(2);
                msaaSpinner.setSelection(1);
                shSpinner.setSelection(2);
                shResSpinner.setSelection(1);
                casSpinner.setSelection(1);
                shDistSpinner.setSelection(1);
                lodSpinner.setSelection(2);
                farSpinner.setSelection(2);
                anisoSpinner.setSelection(1);
                dynBoneBox.setChecked(true);
                updatePreview.run();
            }
        });
        pBalBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View vw) {
                scaleSpinner.setSelection(indexOfInt(SCALE_VALUES, 85));
                vsyncSpinner.setSelection(1);
                queuedSpinner.setSelection(2);
                ppSpinner.setSelection(1);
                msaaSpinner.setSelection(1);
                shSpinner.setSelection(3);
                shResSpinner.setSelection(2);
                casSpinner.setSelection(1);
                shDistSpinner.setSelection(2);
                lodSpinner.setSelection(3);
                farSpinner.setSelection(3);
                anisoSpinner.setSelection(2);
                dynBoneBox.setChecked(false);
                updatePreview.run();
            }
        });
        pMaxBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View vw) {
                scaleSpinner.setSelection(0);
                vsyncSpinner.setSelection(2);
                queuedSpinner.setSelection(2);
                ppSpinner.setSelection(0);
                msaaSpinner.setSelection(3);
                shSpinner.setSelection(3);
                shResSpinner.setSelection(4);
                casSpinner.setSelection(3);
                shDistSpinner.setSelection(4);
                lodSpinner.setSelection(5);
                farSpinner.setSelection(4);
                anisoSpinner.setSelection(3);
                dynBoneBox.setChecked(false);
                updatePreview.run();
            }
        });

        AdapterView.OnItemSelectedListener itemListener = new AdapterView.OnItemSelectedListener() {
            @Override public void onItemSelected(AdapterView<?> p, View v, int pos, long id) { updatePreview.run(); }
            @Override public void onNothingSelected(AdapterView<?> p) { }
        };
        aspectSpinner.setOnItemSelectedListener(itemListener);
        scaleSpinner.setOnItemSelectedListener(itemListener);
        stretchBox.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            @Override public void onCheckedChanged(CompoundButton b, boolean checked) { updatePreview.run(); }
        });

        final int prevRenderer = gfxRenderer;
        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(tr("Экран и графика", "Display & Graphics"))
            .setView(sv)
            .setPositiveButton(tr("Применить", "Apply"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    aspectIdx = aspectSpinner.getSelectedItemPosition();
                    renderScalePct = SCALE_VALUES[scaleSpinner.getSelectedItemPosition()];
                    stretchDisplay = stretchBox.isChecked();
                    gfxRenderer = rendSpinner.getSelectedItemPosition();
                    gfxTargetFps = fpsVals[fpsSpinner.getSelectedItemPosition()];
                    gfxVsync = vsyncVals[vsyncSpinner.getSelectedItemPosition()];
                    gfxMaxQueued = queuedVals[queuedSpinner.getSelectedItemPosition()];
                    gfxPostProcess = ppVals[ppSpinner.getSelectedItemPosition()];
                    gfxMsaa = msaaVals[msaaSpinner.getSelectedItemPosition()];
                    gfxShadows = shVals[shSpinner.getSelectedItemPosition()];
                    gfxShadowRes = shResVals[shResSpinner.getSelectedItemPosition()];
                    gfxShadowCasc = casVals[casSpinner.getSelectedItemPosition()];
                    gfxShadowDist = shDistVals[shDistSpinner.getSelectedItemPosition()];
                    gfxLodBias = lodVals[lodSpinner.getSelectedItemPosition()];
                    gfxFarClip = farVals[farSpinner.getSelectedItemPosition()];
                    gfxAniso = anisoVals[anisoSpinner.getSelectedItemPosition()];
                    gfxDynBones = dynBoneBox.isChecked() ? 1 : 0;
                    activity.applyDisplayMode(viewW, viewH, aspectIdx, renderScalePct, stretchDisplay);
                    pushGraphicsConfig();
                    saveLayout();
                    invalidate();
                    if (gfxRenderer != prevRenderer) {
                        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                            .setTitle(tr("Смена рендера", "Renderer Changed"))
                            .setMessage(tr("Перезапустить игру, чтобы применить выбранный графический API?",
                                "Restart the game to apply the selected Graphics API?"))
                            .setPositiveButton(tr("Перезапустить", "Restart"), new DialogInterface.OnClickListener() {
                                @Override public void onClick(DialogInterface d2, int w2) { activity.restartGame(); }
                            })
                            .setNegativeButton(tr("Позже", "Later"), null)
                            .show();
                    }
                }
            })
            .setNeutralButton(tr("Сброс (Игра)", "Reset (Default)"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    aspectIdx = 0; renderScalePct = 100; stretchDisplay = false;
                    gfxRenderer = 0; gfxTargetFps = 0; gfxVsync = -1; gfxMaxQueued = -1;
                    gfxPostProcess = 0; gfxMsaa = -1; gfxShadows = -1; gfxShadowRes = -1;
                    gfxShadowCasc = -1; gfxShadowDist = 0f; gfxLodBias = 0f; gfxFarClip = 0f;
                    gfxAniso = -1; gfxDynBones = 0;
                    activity.applyDisplayMode(viewW, viewH, 0, 100, false);
                    pushGraphicsConfig();
                    saveLayout();
                    invalidate();
                    if (prevRenderer != 0) {
                        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                            .setTitle(tr("Смена рендера", "Renderer Changed"))
                            .setMessage(tr("Перезапустить игру, чтобы вернуть рендер по умолчанию?",
                                "Restart the game to restore the default Graphics API?"))
                            .setPositiveButton(tr("Перезапустить", "Restart"), new DialogInterface.OnClickListener() {
                                @Override public void onClick(DialogInterface d2, int w2) { activity.restartGame(); }
                            })
                            .setNegativeButton(tr("Позже", "Later"), null)
                            .show();
                    }
                }
            })
            .setNegativeButton(tr("Отмена", "Cancel"), null)
            .show();
    }

    private void showModeDialog() {
        final String[] labels = new String[] {
            tr("Гибрид: 360\u00B0 стик + Touch-камера (Рекомендуется)", "Hybrid: 360\u00B0 Stick + Touch Camera (Recommended)"),
            tr("Геймпад: 360\u00B0 стик + Плавный R-стик", "Gamepad: 360\u00B0 Stick + Smooth R-Stick"),
            tr("ПК: клавиши WASD + мышь", "PC: WASD Keys + Mouse")
        };
        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(tr("Режим управления (Touch)", "Control Mode (Touch)"))
            .setSingleChoiceItems(labels, clampInt(inputMode, MODE_HYBRID, MODE_PC), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int which) {
                    inputMode = which;
                    releaseAll();
                    syncVirtualMode();
                    saveLayout();
                    invalidate();
                    d.dismiss();
                }
            })
            .setNeutralButton(langEn ? "Language: EN -> RU" : "Язык: RU -> EN", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    langEn = !langEn;
                    saveLayout();
                    invalidate();
                    showModeDialog();
                }
            })
            .setNegativeButton(tr("Закрыть", "Close"), null)
            .show();
    }

private void showBtnOptionsDialog(){
final float oS=btnGlobalScale;final int oA=uiAlphaPct,oV=vibeStrength; final boolean oH=showKeyHints,oG=autoHideGamepad;
btnOptPreview=true;invalidate();
LinearLayout l=new LinearLayout(activity);l.setOrientation(LinearLayout.VERTICAL);
int p=(int)(unit*0.28f);l.setPadding(p,p,p,p);
final TextView tS=new TextView(activity),tA=new TextView(activity),tV=new TextView(activity);
final SeekBar sS=new SeekBar(activity),sA=new SeekBar(activity),sV=new SeekBar(activity);
sS.setMax(130);sS.setProgress(clampInt(Math.round(oS*100f)-50,0,130));
sA.setMax(85);sA.setProgress(clampInt(oA-15,0,85));
sV.setMax(100);sV.setProgress(oV);
for(View v:new View[]{tS,sS,tA,sA,tV,sV}){if(v instanceof TextView)((TextView)v).setTextColor(-1);l.addView(v);}
final CheckBox cbH=new CheckBox(activity);cbH.setText(tr("Подсказки клавиш (кружок)","Key Badges (mini circle)"));cbH.setTextColor(-1);cbH.setChecked(oH);
cbH.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener(){@Override public void onCheckedChanged(CompoundButton b,boolean c){showKeyHints=c;invalidate();}});
l.addView(cbH);
final CheckBox cbG=new CheckBox(activity);cbG.setText(tr("Авто-скрытие при геймпаде","Auto-hide on Gamepad"));cbG.setTextColor(-1);cbG.setChecked(oG);
l.addView(cbG);
final Runnable txt=new Runnable(){@Override public void run(){
tS.setText(tr("Размер кнопок: ","Button Size: ")+(50+sS.getProgress())+"%");
tA.setText(tr("Прозрачность: ","Opacity: ")+(15+sA.getProgress())+"%");
int vp=sV.getProgress();
tV.setText(tr("Вибрация: ","Vibration: ")+(vp==0?tr("Выкл","Off"):vp+"%"));
}};txt.run();
SeekBar.OnSeekBarChangeListener ls=new SeekBar.OnSeekBarChangeListener(){
@Override public void onProgressChanged(SeekBar sb,int pr,boolean u){
if(sb==sS)btnGlobalScale=(50+pr)/100f;else if(sb==sA)uiAlphaPct=15+pr;
applyBtnStyle();txt.run();invalidate();
}
@Override public void onStartTrackingTouch(SeekBar sb){}
@Override public void onStopTrackingTouch(SeekBar sb){if(sb==sV)vibrateBtn(sb.getProgress());}
};
sS.setOnSeekBarChangeListener(ls);sA.setOnSeekBarChangeListener(ls);sV.setOnSeekBarChangeListener(ls);
ScrollView sv=new ScrollView(activity);sv.addView(l);
final Runnable rst=new Runnable(){@Override public void run(){btnGlobalScale=oS;uiAlphaPct=oA;vibeStrength=oV;showKeyHints=oH;autoHideGamepad=oG;btnOptPreview=false;applyBtnStyle();invalidate();}};
new AlertDialog.Builder(activity,android.R.style.Theme_DeviceDefault_Dialog_Alert)
.setTitle(tr("Кнопки и вибрация","Buttons & Haptics")).setView(sv)
.setPositiveButton(tr("Сохранить","Save"),new DialogInterface.OnClickListener(){@Override public void onClick(DialogInterface d,int w){
btnGlobalScale=(50+sS.getProgress())/100f;uiAlphaPct=15+sA.getProgress();vibeStrength=sV.getProgress();showKeyHints=cbH.isChecked();autoHideGamepad=cbG.isChecked();if(!autoHideGamepad)gamepadAutoHidden=false;btnOptPreview=false;applyBtnStyle();syncVirtualMode();saveLayout();invalidate();
}})
.setNeutralButton(tr("Сброс","Reset"),new DialogInterface.OnClickListener(){@Override public void onClick(DialogInterface d,int w){
btnGlobalScale=1.18f;uiAlphaPct=100;vibeStrength=45;btnOptPreview=false;showKeyHints=true;autoHideGamepad=true;applyBtnStyle();saveLayout();invalidate();
}})
.setNegativeButton(tr("Отмена","Cancel"),new DialogInterface.OnClickListener(){@Override public void onClick(DialogInterface d,int w){rst.run();}})
.setOnCancelListener(new DialogInterface.OnCancelListener(){@Override public void onCancel(DialogInterface d){rst.run();}}).show();
}
private void showCamSensDialog() {
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (unit * 0.28f);
        layout.setPadding(pad, pad, pad, pad);

        final int initProg = Math.max(0, Math.min(370, Math.round(camSens * 100f) - 30));
        final TextView tv = new TextView(activity);
        tv.setText(tr("Скорость камеры: ", "Camera Sensitivity: ") + (30 + initProg) + "%");
        tv.setTextColor(0xFFFFFFFF);
        layout.addView(tv);

        final SeekBar seek = new SeekBar(activity);
        seek.setMax(370);
        seek.setProgress(initProg);
        seek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean fromUser) { tv.setText(tr("Скорость камеры: ", "Camera Sensitivity: ") + (30 + p) + "%"); }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(seek);

        final int initBoost = Math.max(0, Math.min(150, Math.round(camBoost * 100f) - 100));
        final TextView btv = new TextView(activity);
        btv.setText(tr("Ускорение резких свайпов: ", "Fast Swipe Boost: ") + (100 + initBoost) + "%");
        btv.setTextColor(0xFFFFFFFF);
        layout.addView(btv);

        final SeekBar bseek = new SeekBar(activity);
        bseek.setMax(150);
        bseek.setProgress(initBoost);
        bseek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean fromUser) { btv.setText(tr("Ускорение резких свайпов: ", "Fast Swipe Boost: ") + (100 + p) + "%"); }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(bseek);

        final CheckBox invBox = new CheckBox(activity);
        invBox.setText(tr("Инверсия Y камеры", "Invert Camera Y"));
        invBox.setTextColor(0xFFFFFFFF);
        invBox.setChecked(camInvertY);
        layout.addView(invBox);

        final CheckBox stickCamBox = new CheckBox(activity);
        stickCamBox.setText(tr("Камера через стик x35 (эксперим. вместо мыши)", "Stick Camera x35 (experimental instead of mouse)"));
        stickCamBox.setTextColor(0xFFD0D7DE);
        stickCamBox.setChecked(hybridUseStick);
        layout.addView(stickCamBox);

        final TextView diagTv = new TextView(activity);
        int diag = activity.getMouseHookDiag();
        diagTv.setText(tr("Хук камеры: 0x", "Camera Hook: 0x") + Integer.toHexString(diag));
        diagTv.setTextColor(0xFF9CDCFE);
        layout.addView(diagTv);

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(tr("Настройка камеры", "Camera Settings"))
            .setView(layout)
            .setPositiveButton(tr("Сохранить", "Save"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    camSens = (30 + seek.getProgress()) / 100f;
                    camBoost = (100 + bseek.getProgress()) / 100f;
                    camInvertY = invBox.isChecked();
                    hybridUseStick = stickCamBox.isChecked();
                    setAnalogCamera(0f, 0f);
                    saveLayout();
                }
            })
            .setNegativeButton(tr("Отмена", "Cancel"), null)
            .show();
    }

    private void showAddDialog() {
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (unit * 0.28f);
        layout.setPadding(pad, pad, pad, pad);

        TextView t1 = new TextView(activity);
        t1.setText(tr("Клавиша / действие:", "Key / Action:"));
        layout.addView(t1);

        final Spinner spinner = new Spinner(activity);
        spinner.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_spinner_dropdown_item, KEY_OPTIONS));
        layout.addView(spinner);

        TextView t2 = new TextView(activity);
        t2.setText(tr("Подпись на кнопке:", "Button Label:"));
        layout.addView(t2);

        final EditText labelInput = new EditText(activity);
        labelInput.setInputType(InputType.TYPE_CLASS_TEXT);
        labelInput.setText(KEY_OPTIONS[0].defaultLabel);
        layout.addView(labelInput);

        spinner.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            @Override public void onItemSelected(AdapterView<?> p, View v, int pos, long id) {
                labelInput.setText(KEY_OPTIONS[pos].defaultLabel);
            }
            @Override public void onNothingSelected(AdapterView<?> p) { }
        });

        final TextView sizeText = new TextView(activity);
        sizeText.setText(tr("Размер: 100%", "Size: 100%"));
        layout.addView(sizeText);

        final SeekBar sizeSeek = new SeekBar(activity);
        sizeSeek.setMax(150);
        sizeSeek.setProgress(50);
        sizeSeek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean fromUser) { sizeText.setText(tr("Размер: ", "Size: ") + (50 + p) + "%"); }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(sizeSeek);

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(tr("Добавить кнопку", "Add Button"))
            .setView(layout)
            .setPositiveButton(tr("Добавить", "Add"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    KeyOption opt = (KeyOption) spinner.getSelectedItem();
                    String lbl = labelInput.getText().toString().trim();
                    if (lbl.isEmpty()) lbl = opt.defaultLabel;
                    float sc = (50 + sizeSeek.getProgress()) / 100f;
                    buttons.add(new Btn(lbl, 0.50f, 0.50f, sc, opt.keyCode, opt.mouseBtn, opt.vAction));
                    saveLayout();
                    invalidate();
                }
            })
            .setNegativeButton(tr("Отмена", "Cancel"), null)
            .show();
    }

    private void showEditButtonDialog(final Btn b) {
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (unit * 0.28f);
        layout.setPadding(pad, pad, pad, pad);

        TextView t1 = new TextView(activity);
        t1.setText(tr("Клавиша / действие:", "Key / Action:"));
        layout.addView(t1);

        final Spinner spinner = new Spinner(activity);
        spinner.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_spinner_dropdown_item, KEY_OPTIONS));
        int currentIdx = 0;
        for (int i = 0; i < KEY_OPTIONS.length; i++) {
            if (KEY_OPTIONS[i].keyCode == b.keyCode && KEY_OPTIONS[i].mouseBtn == b.mouseBtn && KEY_OPTIONS[i].vAction == b.vAction) {
                currentIdx = i;
                break;
            }
        }
        spinner.setSelection(currentIdx);
        layout.addView(spinner);

        TextView t2 = new TextView(activity);
        t2.setText(tr("Подпись на кнопке:", "Button Label:"));
        layout.addView(t2);

        final EditText labelInput = new EditText(activity);
        labelInput.setInputType(InputType.TYPE_CLASS_TEXT);
        labelInput.setText(b.label);
        layout.addView(labelInput);

        final int initProg = Math.max(0, Math.min(150, Math.round(b.scale * 100f) - 50));
        final TextView sizeText = new TextView(activity);
        sizeText.setText(tr("Размер: ", "Size: ") + (50 + initProg) + "%");
        layout.addView(sizeText);

        final SeekBar sizeSeek = new SeekBar(activity);
        sizeSeek.setMax(150);
        sizeSeek.setProgress(initProg);
        sizeSeek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean fromUser) { sizeText.setText(tr("Размер: ", "Size: ") + (50 + p) + "%"); }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(sizeSeek);

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(tr("Настройка кнопки: ", "Edit Button: ") + b.label)
            .setView(layout)
            .setPositiveButton(tr("Сохранить", "Save"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    KeyOption opt = (KeyOption) spinner.getSelectedItem();
                    b.keyCode = opt.keyCode;
                    b.mouseBtn = opt.mouseBtn;
                    b.vAction = opt.vAction;
                    String lbl = labelInput.getText().toString().trim();
                    if (!lbl.isEmpty()) b.label = lbl;
                    b.scale = (50 + sizeSeek.getProgress()) / 100f;
                    b.updateHint();
                    saveLayout();
                    invalidate();
                }
            })
            .setNeutralButton(tr("Удалить", "Delete"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    buttons.remove(b);
                    saveLayout();
                    invalidate();
                }
            })
            .setNegativeButton(tr("Отмена", "Cancel"), null)
            .show();
    }

    private void showEditStickDialog() {
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (unit * 0.28f);
        layout.setPadding(pad, pad, pad, pad);

        final int initProg = Math.max(0, Math.min(150, Math.round(stickScale * 100f) - 50));
        final TextView sizeText = new TextView(activity);
        sizeText.setText(tr("Размер стика: ", "Stick Size: ") + (50 + initProg) + "%");
        layout.addView(sizeText);

        final SeekBar sizeSeek = new SeekBar(activity);
        sizeSeek.setMax(150);
        sizeSeek.setProgress(initProg);
        sizeSeek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean fromUser) { sizeText.setText(tr("Размер стика: ", "Stick Size: ") + (50 + p) + "%"); }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(sizeSeek);

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(tr("Настройка стика", "Stick Settings"))
            .setView(layout)
            .setPositiveButton(tr("Сохранить", "Save"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    stickScale = (50 + sizeSeek.getProgress()) / 100f;
                    saveLayout();
                    invalidate();
                }
            })
            .setNeutralButton(tr("Скрыть стик", "Hide Stick"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    stickEnabled = false;
                    saveLayout();
                    invalidate();
                }
            })
            .setNegativeButton(tr("Отмена", "Cancel"), null)
            .show();
    }

    private void showResetDialog() {
        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle(tr("Сбросить раскладку?", "Reset Layout?"))
            .setMessage(tr("Вернуть стандартное расположение кнопок и стика?", "Restore default button and stick layout?"))
            .setPositiveButton(tr("Сбросить", "Reset"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    loadDefaultLayout();
                    knobX = stickCx();
                    knobY = stickCy();
                    saveLayout();
                    invalidate();
                }
            })
            .setNegativeButton(tr("Отмена", "Cancel"), null)
            .show();
    }

    private static int clampInt(int v, int min, int max) {
        return Math.max(min, Math.min(max, v));
    }

    private static float clamp(float v, float min, float max) {
        return Math.max(min, Math.min(max, v));
    }

    private static float dist(float x1, float y1, float x2, float y2) {
        float dx = x1 - x2, dy = y1 - y2;
        return (float) Math.hypot(dx, dy);
    }

    private void updateStick(float x, float y) {
        float scx = stickCx(), scy = stickCy(), sr = stickR(), kr = knobR();
        float maxTravel = Math.max(1f, sr - kr);
        float dx = x - scx;
        float dy = y - scy;
        float d = (float) Math.hypot(dx, dy);
        if (d > maxTravel && d > 0f) {
            dx = dx / d * maxTravel;
            dy = dy / d * maxTravel;
        }
        knobX = scx + dx;
        knobY = scy + dy;

        float nx = dx / maxTravel;
        float ny = dy / maxTravel;

        if ((inputMode == MODE_HYBRID || inputMode == MODE_GAMEPAD) && activity.isBridgeReady()) {
            setStickKeys(false, false, false, false);
            float mag = (float) Math.hypot(nx, ny);
            float dz = 0.10f;
            if (mag <= dz) {
                setAnalogMove(0f, 0f);
            } else {
                float scaled = Math.min(1f, (mag - dz) / (1f - dz));
                float jx = (nx / mag) * scaled;
                float jy = (-ny / mag) * scaled;
                setAnalogMove(jx, jy);
            }
        } else {
            setAnalogMove(0f, 0f);
            float dz = 0.28f;
            setStickKeys(ny < -dz, nx < -dz, ny > dz, nx > dz);
        }
    }

    private void resetStick() {
        knobX = stickCx();
        knobY = stickCy();
        setAnalogMove(0f, 0f);
        setStickKeys(false, false, false, false);
    }

    private void setAnalogMove(float x, float y) {
        if (Math.abs(x - sentMoveX) > 0.002f || (x == 0f && sentMoveX != 0f)) {
            sentMoveX = x;
            activity.setVirtualAxis(BrcTouchActivity.AXIS_MOVE_X, x);
            activity.setVirtualAxis(BrcTouchActivity.AXIS_MENU_X, x);
        }
        if (Math.abs(y - sentMoveY) > 0.002f || (y == 0f && sentMoveY != 0f)) {
            sentMoveY = y;
            activity.setVirtualAxis(BrcTouchActivity.AXIS_MOVE_Y, y);
            activity.setVirtualAxis(BrcTouchActivity.AXIS_MENU_Y, y);
        }
    }

    private void setAnalogCamera(float x, float y) {
        if (Math.abs(x - sentCamX) > 0.002f || (x == 0f && sentCamX != 0f)) {
            sentCamX = x;
            activity.setVirtualAxis(BrcTouchActivity.AXIS_CAMERA_X, x);
        }
        if (Math.abs(y - sentCamY) > 0.002f || (y == 0f && sentCamY != 0f)) {
            sentCamY = y;
            activity.setVirtualAxis(BrcTouchActivity.AXIS_CAMERA_Y, y);
        }
    }

    private void setStickKeys(boolean w, boolean a, boolean s, boolean d) {
        if (w != wHeld) { wHeld = w; activity.sendKey(KeyEvent.KEYCODE_W, w); }
        if (a != aHeld) { aHeld = a; activity.sendKey(KeyEvent.KEYCODE_A, a); }
        if (s != sHeld) { sHeld = s; activity.sendKey(KeyEvent.KEYCODE_S, s); }
        if (d != dHeld) { dHeld = d; activity.sendKey(KeyEvent.KEYCODE_D, d); }
    }

    private void pressBtn(Btn b, boolean down) {
        boolean ready = activity.isBridgeReady();
        if (ready && (inputMode == MODE_HYBRID || inputMode == MODE_GAMEPAD)) {
            boolean isTrick = (b.vAction == BrcTouchActivity.BTN_TRICK1
                || b.vAction == BrcTouchActivity.BTN_TRICK2
                || b.vAction == BrcTouchActivity.BTN_TRICK3);
            if (isTrick || (inputMode == MODE_GAMEPAD && b.vAction >= 0)) {
                activity.setVirtualButton(b.vAction, down);
                return;
            }
        }
        if (b.keyCode != 0) activity.sendKey(b.keyCode, down);
        if (b.mouseBtn != 0) activity.sendMouseButton(b.mouseBtn, down);
    }

    public void releaseAll() {
        skipPid = -1;
        titlePid = -1;
        seqNextPid = -1;
        camPid = -1;
        uiHandler.removeCallbacks(camStopRunnable);
        setAnalogCamera(0f, 0f);
        if (stickPid != -1 || wHeld || aHeld || sHeld || dHeld || sentMoveX != 0f || sentMoveY != 0f) {
            stickPid = -1;
            resetStick();
        }
        for (Btn b : buttons) {
            if (b.pid != -1) {
                b.pid = -1;
                pressBtn(b, false);
            }
        }
        activity.clearVirtualButtons();
        syncVirtualMode();
        invalidate();
    }
}
