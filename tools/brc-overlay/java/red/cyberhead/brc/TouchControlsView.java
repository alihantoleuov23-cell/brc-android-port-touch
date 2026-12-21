package red.cyberhead.brc;

import android.app.ActivityManager;
import android.app.Dialog;
import android.content.Context;
import android.content.DialogInterface;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.system.Os;
import android.system.OsConstants;
import android.util.TypedValue;
import java.io.BufferedReader;
import java.io.FileReader;
import android.os.Handler;
import android.os.Build;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.Looper;
import android.os.SystemClock;
import android.view.Choreographer;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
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
    private final RectF recBtnRect = new RectF();
    private final Paint recBgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint recStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint recTextPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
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
    private int m3Primary = 0xFFC9C4FF;
    private int m3OnPrimary = 0xFF221D4A;
    private final Paint hudDotPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint topTextActivePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint zoneGuidePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint camHandleTextPaint = new Paint(Paint.ANTI_ALIAS_FLAG);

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
    private boolean stickExpandHit = true;
    private int stickHitPct = 185;
    private float knobX, knobY;
    private int stickPid = -1;
    private boolean wHeld, aHeld, sHeld, dHeld;

    private int camPid = -1;
    private float camLastX, camLastY;
    private float camSens = 2.20f;
    private float camBoost = 1.90f;
    private int camZoneLeftPct = 32;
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
    private boolean editDraggingCamLine = false;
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

        m3Primary = M3Ui.primaryColor(activity);
        m3OnPrimary = M3Ui.onPrimaryColor(activity);

        bgPaint.setColor(0xCC211F2A);
        bgPaint.setStyle(Paint.Style.FILL);

        activePaint.setColor((0xEA << 24) | (m3Primary & 0x00FFFFFF));
        activePaint.setStyle(Paint.Style.FILL);

        editPaint.setColor(0x55383358);
        editPaint.setStyle(Paint.Style.FILL);

        strokePaint.setColor(0x4DFFFFFF);
        strokePaint.setStyle(Paint.Style.STROKE);

        editStrokePaint.setColor((0xD8 << 24) | (m3Primary & 0x00FFFFFF));
        editStrokePaint.setStyle(Paint.Style.STROKE);

        knobPaint.setColor(0xCCEFEBFF);
        knobPaint.setStyle(Paint.Style.FILL);

        knobRingPaint.setColor(0xEEFFFFFF);
        knobRingPaint.setStyle(Paint.Style.STROKE);

        textPaint.setColor(0xFFF3EFF8);
        textPaint.setTypeface(M3Ui.TF_BOLD);
        textPaint.setTextAlign(Paint.Align.CENTER);

        topTextActivePaint.setColor(m3OnPrimary);
        topTextActivePaint.setTypeface(M3Ui.TF_BOLD);
        topTextActivePaint.setTextAlign(Paint.Align.CENTER);

        zoneGuidePaint.setColor((0x9E << 24) | (m3Primary & 0x00FFFFFF));
        zoneGuidePaint.setStyle(Paint.Style.STROKE);

        camHandleTextPaint.setColor(0xFFF3EFF8);
        camHandleTextPaint.setTypeface(M3Ui.TF_BOLD);
        camHandleTextPaint.setTextAlign(Paint.Align.CENTER);

        hudBgPaint.setColor(0xC41A1821);
        hudBgPaint.setStyle(Paint.Style.FILL);

        hudTextPaint.setColor(0xFFE6E0EE);
        hudTextPaint.setTypeface(M3Ui.TF_BOLD);
        hudTextPaint.setFontFeatureSettings("tnum");
        hudTextPaint.setTextAlign(Paint.Align.LEFT);

        hudFpsPaint.setColor(M3Ui.SUCCESS);
        hudFpsPaint.setTypeface(M3Ui.TF_BOLD);
        hudFpsPaint.setFontFeatureSettings("tnum");
        hudFpsPaint.setTextAlign(Paint.Align.LEFT);

        hudDotPaint.setColor(M3Ui.SUCCESS);
        hudDotPaint.setStyle(Paint.Style.FILL);

        padBgPaint.setColor(0x42211F2A);
        padBgPaint.setStyle(Paint.Style.FILL);

        padActivePaint.setColor((0x55 << 24) | (m3Primary & 0x00FFFFFF));
        padActivePaint.setStyle(Paint.Style.FILL);

        padStrokePaint.setColor(0x40FFFFFF);
        padStrokePaint.setStyle(Paint.Style.STROKE);

        padTextPaint.setColor(0x7AF3EFF8);
        padTextPaint.setTypeface(M3Ui.TF_BOLD);
        padTextPaint.setTextAlign(Paint.Align.CENTER);
        recBgPaint.setColor(0xCC54262B);
        recBgPaint.setStyle(Paint.Style.FILL);
        recStrokePaint.setColor(0xFFFF6B6B);
        recStrokePaint.setStyle(Paint.Style.STROKE);
        recTextPaint.setColor(0xFFFFD6D6);
        recTextPaint.setTypeface(M3Ui.TF_BOLD);
        recTextPaint.setTextAlign(Paint.Align.CENTER);
        initBtnPaints();
    }
private void initBtnPaints(){
btnBgPaint.setStyle(Paint.Style.FILL);btnActivePaint.setStyle(Paint.Style.FILL);
btnStrokePaint.setStyle(Paint.Style.STROKE);btnKnobPaint.setStyle(Paint.Style.FILL);
btnKnobRingPaint.setStyle(Paint.Style.STROKE);
btnTextPaint.setTextAlign(Paint.Align.CENTER);btnTextPaint.setTypeface(M3Ui.TF_BOLD);
badgeBgPaint.setStyle(Paint.Style.FILL);badgeTextPaint.setTextAlign(Paint.Align.CENTER);badgeTextPaint.setTypeface(M3Ui.TF_BOLD);
applyBtnStyle();
}
private void applyBtnStyle(){
float a=clampInt(uiAlphaPct,15,100)/100f;
btnBgPaint.setColor((Math.round(0x52*a)<<24)|0x1D1B24);
btnActivePaint.setColor((Math.round(0xA4*a)<<24)|0x6D66CC);
btnStrokePaint.setColor((Math.round(0x90*a)<<24)|0xE4DFF6);
btnKnobPaint.setColor((Math.round(0xAD*a)<<24)|0xEFEBFF);
btnKnobRingPaint.setColor((Math.round(0xE0*a)<<24)|0xFFFFFF);
btnTextPaint.setColor((Math.round(0xF2*a)<<24)|0xF5F2FC);
badgeBgPaint.setColor((Math.round(0xDA*a)<<24)|0x262431);
badgeTextPaint.setColor((Math.round(0xEE*a)<<24)|0xEDE8FA);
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
int fc = f>=50?(spike?0xFFFFD670:M3Ui.SUCCESS):(f>=30?0xFFFFD670:0xFFFFB4AB);
hudFpsPaint.setColor(fc); hudDotPaint.setColor(fc);
}else if(!BrcTouchActivity.nativeLoaded){cachedFpsStr="!SO ERR";hudFpsPaint.setColor(0xFFFF6B6B); hudDotPaint.setColor(0xFFFF6B6B);}else{cachedFpsStr="-- FPS";hudFpsPaint.setColor(0xFFC5BFCF); hudDotPaint.setColor(0xFFC5BFCF);}
cachedFpsW=hudFpsPaint.measureText(cachedFpsStr);
}
if(force||appRamMb!=lastHudRam||Math.abs(freeRamGb-lastHudFree)>=0.05f||Math.abs(totalRamGb-lastHudTot)>=0.5f){
lastHudRam=appRamMb;lastHudFree=freeRamGb;lastHudTot=totalRamGb;
cachedRamStr=appRamMb>=1024?String.format(Locale.US," | RAM %.2fG (%.1f/%.0fG)",appRamMb/1024f,freeRamGb,totalRamGb):String.format(Locale.US," | RAM %dM (%.1f/%.0fG)",appRamMb,freeRamGb,totalRamGb);
cachedRamW=hudTextPaint.measureText(cachedRamStr);
}
}

    private boolean isInSequenceState() {
        return uiState == BrcTouchActivity.UI_STATE_SEQUENCE;
    }

    private boolean isGameplayState() {
        return uiState == BrcTouchActivity.UI_STATE_GAMEPLAY;
    }

    private boolean isControlsActive() {
        return controlsVisible && !gamepadAutoHidden && (editMode || isGameplayState());
    }

    private float camZoneLeftX() {
        return viewW * (clampInt(camZoneLeftPct, 0, 75) / 100f);
    }

    private boolean isTouchCameraAllowed(float x) {
        return !editMode && controlsVisible && !gamepadAutoHidden && isGameplayState() && x >= camZoneLeftX();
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
        if (!BrcTouchActivity.nativeLoaded) {
            uiHandler.postDelayed(new Runnable() {
                @Override public void run() {
                    String err = BrcTouchActivity.nativeLoadError;
                    Toast.makeText(activity, "libbrcoverlay.so failed: " + (err != null ? err : "unknown"), Toast.LENGTH_LONG).show();
                }
            }, 1200);
        }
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
    private float stickHitR() { return stickR() * (stickExpandHit ? (clampInt(stickHitPct, 120, 260) / 100f) : 1.10f); }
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
        zoneGuidePaint.setStrokeWidth(Math.max(2f, unit * 0.032f));
        zoneGuidePaint.setPathEffect(new DashPathEffect(new float[] { Math.max(6f, unit * 0.16f), Math.max(4f, unit * 0.11f) }, 0f));
        camHandleTextPaint.setTextSize(unit * 0.21f);
        knobRingPaint.setStrokeWidth(Math.max(2f, unit * 0.025f));
btnStrokePaint.setStrokeWidth(strokePaint.getStrokeWidth());btnKnobRingPaint.setStrokeWidth(knobRingPaint.getStrokeWidth());
        textPaint.setTextSize(unit * 0.23f);
        topTextActivePaint.setTextSize(unit * 0.23f);
        padTextPaint.setTextSize(unit * 0.22f);
        recTextPaint.setTextSize(unit * 0.22f);
        recStrokePaint.setStrokeWidth(Math.max(2f, unit * 0.028f));
        hudTextPaint.setTextSize(unit * 0.22f);
        hudFpsPaint.setTextSize(unit * 0.22f);
Paint.FontMetrics hfm=hudTextPaint.getFontMetrics();cachedHudOff=-(hfm.ascent+hfm.descent)*0.5f;applyBtnStyle();updateHudCache(true);

        float bw = unit * 0.84f, aw = unit * 0.94f, mw = unit * 1.02f, rw = unit * 0.98f, bh = unit * 0.46f, gap = unit * 0.06f, top = unit * 0.14f;
        float cx = w * 0.5f;
        float padLeft = unit * 0.18f;
        padToggleRect.set(padLeft, top, padLeft + bw, top + bh);
        recBtnRect.set(padToggleRect.right + gap, top, padToggleRect.right + gap + unit * 0.88f, top + bh);
        editToggleRect.set(cx - bw * 0.5f, top, cx + bw * 0.5f, top + bh);

        resBtnRect.set(editToggleRect.left - bw - gap, top, editToggleRect.left - gap, top + bh);
        modeBtnRect.set(resBtnRect.left - mw - gap, top, resBtnRect.left - gap, top + bh);
        addBtnRect.set(modeBtnRect.left - aw - gap, top, modeBtnRect.left - gap, top + bh);
        savBtnRect.set(addBtnRect.left - bw - gap, top, addBtnRect.left - gap, top + bh);

        fpsBtnRect.set(editToggleRect.right + gap, top, editToggleRect.right + bw + gap, top + bh);
        camBtnRect.set(fpsBtnRect.right + gap, top, fpsBtnRect.right + bw + gap, top + bh);
        modBtnRect.set(camBtnRect.right + gap, top, camBtnRect.right + bw + gap, top + bh);
        resetBtnRect.set(modBtnRect.right + gap, top, modBtnRect.right + rw + gap, top + bh);
        float lw = unit * 0.68f;
        langBtnRect.set(resetBtnRect.right + gap, top, resetBtnRect.right + lw + gap, top + bh);
        btnOptRect.set(langBtnRect.right + gap, top, langBtnRect.right + bw + gap, top + bh);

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
        stickExpandHit = true;
        stickHitPct = 185;
        camSens = 2.20f;
        camBoost = 1.90f;
        camZoneLeftPct = 32;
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
            root.put("stickExpandHit", stickExpandHit);
            root.put("stickHitPct", stickHitPct);
            root.put("camSens", camSens);
            root.put("camBoost", camBoost);
            root.put("camZoneLeftPct", camZoneLeftPct);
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
            stickExpandHit = root.optBoolean("stickExpandHit", true);
            stickHitPct = clampInt(root.optInt("stickHitPct", 185), 120, 260);
            int layoutVer = root.optInt("layoutVer", 1);
            camSens = (float) root.optDouble("camSens", 2.20);
            camBoost = (float) root.optDouble("camBoost", 1.90);
            camZoneLeftPct = clampInt(root.optInt("camZoneLeftPct", 32), 0, 75);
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
        boolean wantMouse = isGameplayState() && controlsVisible && !gamepadAutoHidden && !editMode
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
            boolean skAct = skipPid != -1;
            drawTopPill(canvas, skipBtnRect, tr("ПРОПУСК", "SKIP"), skAct, false);
            boolean nxAct = seqNextPid != -1;
            canvas.drawCircle(seqNextCx, seqNextCy, seqNextR, nxAct ? activePaint : bgPaint);
            canvas.drawCircle(seqNextCx, seqNextCy, seqNextR, strokePaint);
            drawCenteredText(canvas, "A", seqNextCx, seqNextCy, nxAct ? topTextActivePaint : textPaint);
            if (showHud) drawHud(canvas);
            return;
        }
        if (!editMode && uiState == BrcTouchActivity.UI_STATE_TITLE) {
            if (showHud) drawHud(canvas);
            return;
        }

        float padR = padToggleRect.height() * 0.5f;
        canvas.drawRoundRect(padToggleRect, padR, padR, (controlsVisible && !gamepadAutoHidden) ? padBgPaint : padActivePaint);
        canvas.drawRoundRect(padToggleRect, padR, padR, editMode ? editStrokePaint : padStrokePaint);
        String padLabel = !controlsVisible ? "PAD OFF" : (gamepadAutoHidden ? "PAD GP" : "PAD");
        drawCenteredText(canvas, padLabel, padToggleRect.centerX(), padToggleRect.centerY(), padTextPaint);

        if (!editMode) {
            boolean recOn = activity.isDiagRecording();
            float recR = recBtnRect.height() * 0.5f;
            canvas.drawRoundRect(recBtnRect, recR, recR, recOn ? recBgPaint : bgPaint);
            canvas.drawRoundRect(recBtnRect, recR, recR, recOn ? recStrokePaint : strokePaint);
            drawCenteredText(canvas, recOn ? "● REC" : "REC", recBtnRect.centerX(), recBtnRect.centerY(), recOn ? recTextPaint : textPaint);
        }

        if (editMode || (controlsVisible || uiState == BrcTouchActivity.UI_STATE_MENU)) {
            drawTopPill(canvas, editToggleRect, editMode ? "DONE" : "EDIT", editMode, editMode);
        }

        if (editMode) {
            drawTopPill(canvas, savBtnRect, "SAV", false, true);
            drawTopPill(canvas, addBtnRect, "+ ADD", false, true);
            drawTopPill(canvas, modeBtnRect, shortModeLabel(), false, true);

            boolean customRes = (aspectIdx != 0 || renderScalePct < 100 || stretchDisplay
                || gfxRenderer != 0 || gfxTargetFps != 0 || gfxVsync >= 0 || gfxMaxQueued > 0
                || gfxPostProcess != 0 || gfxMsaa >= 0 || gfxShadows >= 0 || gfxShadowRes >= 0
                || gfxShadowCasc > 0 || gfxShadowDist > 0.5f || gfxLodBias > 0.05f
                || gfxFarClip > 1f || gfxAniso >= 0 || gfxDynBones != 0);
            drawTopPill(canvas, resBtnRect, "RES", customRes, true);
            drawTopPill(canvas, fpsBtnRect, "FPS", showHud, true);
            drawTopPill(canvas, camBtnRect, "CAM", false, true);

            boolean modsOn = (modFov >= 45f || modSpeedMult > 1.01f || modJumpMult > 1.01f || modInfBoost || modNoPolice);
            drawTopPill(canvas, modBtnRect, "MOD", modsOn, true);
            drawTopPill(canvas, resetBtnRect, "RESET", false, true);
            drawTopPill(canvas, langBtnRect, langEn ? "EN" : "RU", langEn, true);
            drawTopPill(canvas, btnOptRect, "BTN", false, true);
        }

        if (showHud && !editMode) {
            drawHud(canvas);
        }

        if (!isControlsActive() && !editMode) return;

        boolean ue=editMode&&!btnOptPreview;Paint st=ue?editStrokePaint:btnStrokePaint,fill=ue?editPaint:btnBgPaint;

        if (stickEnabled) {
            float scx = stickCx(), scy = stickCy(), sr = stickR(), kr = knobR();
            if ((editMode || btnOptPreview) && stickExpandHit) {
                canvas.drawCircle(scx, scy, stickHitR(), zoneGuidePaint);
            }
            canvas.drawCircle(scx, scy, sr, fill);
            canvas.drawCircle(scx, scy, sr, st);
            float kx = editMode ? scx : knobX;
            float ky = editMode ? scy : knobY;
            canvas.drawCircle(kx, ky, kr, stickPid!=-1?btnActivePaint:btnKnobPaint);
            canvas.drawCircle(kx, ky, kr, btnKnobRingPaint);
        }
        if (editMode && !btnOptPreview) {
            float camX = camZoneLeftX();
            float lineTop = padToggleRect.bottom + unit * 0.14f;
            float lineBot = viewH - unit * 0.12f;
            if (camZoneLeftPct > 0) {
                canvas.drawLine(camX, lineTop, camX, lineBot, zoneGuidePaint);
            }
            float hw = unit * 0.86f, hh = unit * 0.42f;
            float hcx = clamp(camX, hw * 0.5f + unit * 0.08f, viewW - hw * 0.5f - unit * 0.08f);
            float hcy = viewH * 0.50f;
            tmpArcRect.set(hcx - hw * 0.5f, hcy - hh * 0.5f, hcx + hw * 0.5f, hcy + hh * 0.5f);
            canvas.drawRoundRect(tmpArcRect, hh * 0.5f, hh * 0.5f, editDraggingCamLine ? activePaint : bgPaint);
            canvas.drawRoundRect(tmpArcRect, hh * 0.5f, hh * 0.5f, editStrokePaint);
            drawCenteredText(canvas, "\u2194 " + camZoneLeftPct + "%", hcx, hcy, editDraggingCamLine ? topTextActivePaint : camHandleTextPaint);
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

private void drawTopPill(Canvas canvas, RectF r, String label, boolean active, boolean editStyle) {
        float rad = r.height() * 0.5f;
        canvas.drawRoundRect(r, rad, rad, active ? activePaint : bgPaint);
        if (!active) canvas.drawRoundRect(r, rad, rad, editStyle ? editStrokePaint : strokePaint);
        drawCenteredText(canvas, label, r.centerX(), r.centerY(), active ? topTextActivePaint : textPaint);
    }

private void drawHud(Canvas canvas){
float dotR=Math.max(3f,unit*0.042f),dotGap=dotR*2.8f;
float px=unit*0.18f,bw=cachedFpsW+cachedRamW+px*2f+dotGap,bh=unit*0.42f,rad=bh*0.5f;
float rt=(!editMode&&isInSequenceState())?(skipBtnRect.left-unit*0.14f):(viewW-unit*0.18f),tp=unit*0.14f;
hudRect.set(rt-bw,tp,rt,tp+bh);
canvas.drawRoundRect(hudRect,rad,rad,hudBgPaint);canvas.drawRoundRect(hudRect,rad,rad,strokePaint);
canvas.drawCircle(hudRect.left+px+dotR,hudRect.centerY(),dotR,hudDotPaint);
float bl=hudRect.centerY()+cachedHudOff;
canvas.drawText(cachedFpsStr,hudRect.left+px+dotGap,bl,hudFpsPaint);
canvas.drawText(cachedRamStr,hudRect.left+px+dotGap+cachedFpsW,bl,hudTextPaint);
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

            if (!editMode && recBtnRect.contains(x, y)) {
                if (action == MotionEvent.ACTION_DOWN) {
                    vibrateBtn(vibeStrength);
                    activity.toggleDiagRecording();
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
                        editDraggingCamLine = false;
                        editDraggingBtn = null;
                        editDownX = x;
                        editDownY = y;
                        editStartNx = stickNx;
                        editStartNy = stickNy;
                        editMoved = false;
                        invalidate();
                        return true;
                    }
                    float camX = camZoneLeftX();
                    float hw = unit * 0.86f, hh = unit * 0.42f;
                    float hcx = clamp(camX, hw * 0.5f + unit * 0.08f, viewW - hw * 0.5f - unit * 0.08f);
                    float hcy = viewH * 0.50f;
                    boolean onHandle = Math.abs(x - hcx) <= hw * 0.65f && Math.abs(y - hcy) <= hh * 0.85f;
                    boolean onLine = camZoneLeftPct > 0 && y > padToggleRect.bottom + unit * 0.10f && Math.abs(x - camX) <= unit * 0.28f;
                    if (onHandle || onLine) {
                        editPid = pid;
                        editDraggingCamLine = true;
                        editDraggingStick = false;
                        editDraggingBtn = null;
                        editDownX = x;
                        editDownY = y;
                        editMoved = false;
                        invalidate();
                        return true;
                    }
                }
                return true;
            }

            if (!isControlsActive()) return false;

            if (stickEnabled && stickPid == -1 && dist(x, y, stickCx(), stickCy()) <= stickR() * 1.05f) {
                stickPid = pid;
                syncVirtualMode();
                updateStick(x, y);
                invalidate();
                return true;
            }

            for (int i = buttons.size() - 1; i >= 0; i--) {
                Btn b = buttons.get(i);
                if (b.pid == -1 && dist(x, y, b.cx(viewW), b.cy(viewH)) <= b.r(unit)*btnGlobalScale*1.18f) {
                    b.pid = pid;vibrateBtn(vibeStrength);
                    pressBtn(b, true);
                    invalidate();
                    return true;
                }
            }

            if (stickEnabled && stickPid == -1 && dist(x, y, stickCx(), stickCy()) <= stickHitR()) {
                stickPid = pid;
                syncVirtualMode();
                updateStick(x, y);
                invalidate();
                return true;
            }

            if (camPid == -1 && isTouchCameraAllowed(x)) {
                camPid = pid;
                camLastX = x;
                camLastY = y;
                pendingCamDx = 0f;
                pendingCamDy = 0f;
                syncVirtualMode();
                long now = SystemClock.uptimeMillis();
                lastCamMoveMs = now;
                prevCamEventMs = now;
                return true;
            }
            return false;
        }

        if (action == MotionEvent.ACTION_MOVE) {
            if (editMode && editPid != -1) {
                int eIdx = e.findPointerIndex(editPid);
                if (eIdx >= 0) {
                    float x = e.getX(eIdx);
                    float y = e.getY(eIdx);
                    if (dist(x, y, editDownX, editDownY) > unit * 0.14f) editMoved = true;
                    if (editMoved) {
                        if (editDraggingCamLine) {
                            camZoneLeftPct = clampInt(Math.round((x / Math.max(1f, viewW)) * 100f), 0, 75);
                        } else {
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
                if (!isGameplayState()) {
                    camPid = -1;
                    smoothCamX = 0f;
                    smoothCamY = 0f;
                    setAnalogCamera(0f, 0f);
                } else {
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
                boolean tappedCamLine = editDraggingCamLine;
                editPid = -1;
                editDraggingBtn = null;
                editDraggingStick = false;
                editDraggingCamLine = false;
                if (wasTap) {
                    if (tappedBtn != null) showEditButtonDialog(tappedBtn);
                    else if (tappedStick) showEditStickDialog();
                    else if (tappedCamLine) showCamSensDialog();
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
            return handled;
        }

        if (action == MotionEvent.ACTION_CANCEL) {
            editPid = -1;
            editDraggingBtn = null;
            editDraggingStick = false;
            editDraggingCamLine = false;
            camPid = -1;
            uiHandler.removeCallbacks(camStopRunnable);
            releaseAll();
            return true;
        }

        return false;
    }

    private Dialog activeModDlg;

    private TextView tunerChip(String text, boolean active, boolean accent, View.OnClickListener l) {
        TextView tv = new TextView(activity);
        tv.setText(text);
        tv.setAllCaps(false);
        tv.setSingleLine(true);
        tv.setTypeface(M3Ui.TF_BOLD);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11f);
        tv.setGravity(Gravity.CENTER);
        int hp = M3Ui.dp(activity, 9);
        int vp = M3Ui.dp(activity, 5);
        tv.setPadding(hp, vp, hp, vp);
        tv.setMinHeight(M3Ui.dp(activity, 28));
        int bg = accent ? M3Ui.primaryColor(activity) : (active ? 0xCC7B6BFF : 0x552B2838);
        int fg = accent ? 0xFF14111D : 0xFFFFFFFF;
        int st = active ? 0xCCFFFFFF : 0x33FFFFFF;
        tv.setTextColor(fg);
        tv.setBackground(M3Ui.roundBg(bg, M3Ui.dpF(activity, 999f), M3Ui.dp(activity, 1), st));
        tv.setOnClickListener(l);
        return tv;
    }

    private void setTunerChipActive(TextView tv, boolean active) {
        int bg = active ? 0xCC7B6BFF : 0x552B2838;
        int st = active ? 0xCCFFFFFF : 0x33FFFFFF;
        tv.setTextColor(0xFFFFFFFF);
        tv.setBackground(M3Ui.roundBg(bg, M3Ui.dpF(activity, 999f), M3Ui.dp(activity, 1), st));
    }

    private final class Skin3DGizmoView extends View {
        private final String skinPath;
        private final BrcTouchActivity.SkinTunerData td;
        private final float[] anchors = new float[32];
        private final Paint pFill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pStroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pText = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pInfo = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pAxis = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Handler poll = new Handler(Looper.getMainLooper());
        private boolean alive = true;
        private int selObj = BrcTouchActivity.SkinTunerData.OBJ_MODEL;
        private int editMode = 0; // 0=Move, 1=Scale, 2=Rotate
        private int dragKind = -1; // -1=none, 0=X, 1=Y, 2=Z, 3=center, 4=camera, 5=pinch
        private float lastX = 0f, lastY = 0f;
        private float lastPinchDist = 0f;
        private Runnable onObjChanged;
        private final String[] objNames = new String[] {
            tr("Перс", "Char"), tr("Доска", "Board"), "BMX",
            tr("Рол L", "Sk L"), tr("Рол R", "Sk R"), tr("Буст", "Boost")
        };

        private final Runnable tick = new Runnable() {
            @Override public void run() {
                if (!alive) return;
                invalidate();
                poll.postDelayed(this, 24L);
            }
        };

        Skin3DGizmoView(Context ctx, String path, BrcTouchActivity.SkinTunerData data) {
            super(ctx);
            this.skinPath = path;
            this.td = data;
            pText.setTextSize(M3Ui.dpF(ctx, 11f));
            pText.setTypeface(M3Ui.TF_BOLD);
            pText.setTextAlign(Paint.Align.CENTER);
            pInfo.setTextSize(M3Ui.dpF(ctx, 11f));
            pInfo.setTypeface(M3Ui.TF_BOLD);
            pInfo.setTextAlign(Paint.Align.LEFT);
            pStroke.setStyle(Paint.Style.STROKE);
            pAxis.setStyle(Paint.Style.STROKE);
            pAxis.setStrokeCap(Paint.Cap.ROUND);
            poll.post(tick);
        }

        void setOnObjChanged(Runnable r) { onObjChanged = r; }
        int getSelectedObj() { return selObj; }
        void setSelectedObj(int idx) {
            selObj = clampInt(idx, 0, BrcTouchActivity.SkinTunerData.OBJ_COUNT - 1);
            activity.setTunerGizmoActive(alive, selObj);
            if (onObjChanged != null) onObjChanged.run();
            invalidate();
        }
        void setEditMode(int mode) { editMode = clampInt(mode, 0, 2); invalidate(); }
        void stop() {
            alive = false;
            poll.removeCallbacks(tick);
            activity.saveSkinTunerData(skinPath, td);
            activity.setTunerGizmoActive(false, 0);
        }

        private float dist(float ax, float ay, float bx, float by) {
            float dx = ax - bx, dy = ay - by;
            return (float) Math.sqrt(dx * dx + dy * dy);
        }

        private float distToSeg(float px, float py, float ax, float ay, float bx, float by) {
            float abx = bx - ax, aby = by - ay;
            float len2 = abx * abx + aby * aby;
            if (len2 < 1f) return dist(px, py, ax, ay);
            float t = Math.max(0f, Math.min(1f, ((px - ax) * abx + (py - ay) * aby) / len2));
            return dist(px, py, ax + t * abx, ay + t * aby);
        }

        private void syncAndSave(boolean persist) {
            if (td.mirror && selObj == BrcTouchActivity.SkinTunerData.OBJ_SKATE_L) {
                td.syncRightFromLeftMirrored();
            } else if (td.mirror && selObj == BrcTouchActivity.SkinTunerData.OBJ_SKATE_R) {
                td.syncLeftFromRightMirrored();
            }
            if (persist) activity.saveSkinTunerData(skinPath, td);
            else activity.applySkinTunerLive(td);
        }

        private void clampObj(int idx) {
            float lim = (idx == 0 || idx == 2) ? 1.50f : 0.80f;
            for (int a = 0; a < 3; a++) {
                td.pos[idx][a] = Math.max(-lim, Math.min(lim, td.pos[idx][a]));
                td.rot[idx][a] = Math.max(-180f, Math.min(180f, td.rot[idx][a]));
            }
            td.scale[idx] = Math.max(0.35f, Math.min(2.50f, td.scale[idx]));
        }

        @Override
        protected void onDraw(Canvas c) {
            super.onDraw(c);
            float w = getWidth(), h = getHeight();
            if (w < 10f || h < 10f) return;
            Context ctx = getContext();
            boolean ok = activity.getTunerAnchors(anchors);

            // Always-visible compact readout badge in top-left corner
            String info = ok
                ? String.format(Locale.US, "%s  X:%+.2f  Y:%+.2f  Z:%+.2f  ·  %.2fx",
                    objNames[selObj], td.pos[selObj][0], td.pos[selObj][1], td.pos[selObj][2], td.scale[selObj])
                : tr("Ожидание 3D сцены...", "Waiting for 3D scene...");
            float padX = M3Ui.dpF(ctx, 10f);
            float th = M3Ui.dpF(ctx, 26f);
            float tw = pInfo.measureText(info) + padX * 2f;
            float bx = M3Ui.dpF(ctx, 10f);
            float by = M3Ui.dpF(ctx, 8f);
            pFill.setColor(0xAA16141F);
            c.drawRoundRect(new RectF(bx, by, bx + tw, by + th), th * 0.5f, th * 0.5f, pFill);
            pStroke.setColor(0x33FFFFFF);
            pStroke.setStrokeWidth(M3Ui.dpF(ctx, 1f));
            c.drawRoundRect(new RectF(bx, by, bx + tw, by + th), th * 0.5f, th * 0.5f, pStroke);
            pInfo.setColor(0xFFFFFFFF);
            c.drawText(info, bx + padX, by + th * 0.66f, pInfo);

            if (!ok) return;

            // Subtle small dots for non-selected objects (no overlapping text labels!)
            float rDot = M3Ui.dpF(ctx, 6.5f);
            for (int i = 0; i < BrcTouchActivity.SkinTunerData.OBJ_COUNT; i++) {
                if (i == selObj || anchors[i * 3] < 0.5f) continue;
                float cx = anchors[i * 3 + 1] * w;
                float cy = anchors[i * 3 + 2] * h;
                if (cx < -20f || cx > w + 20f || cy < -20f || cy > h + 20f) continue;
                pFill.setColor(0x99181620);
                c.drawCircle(cx, cy, rDot, pFill);
                pStroke.setColor(0xCCFFFFFF);
                pStroke.setStrokeWidth(M3Ui.dpF(ctx, 1.5f));
                c.drawCircle(cx, cy, rDot, pStroke);
            }

            // Crisp single gizmo on the currently selected object
            if (anchors[selObj * 3] > 0.5f) {
                float ox = anchors[selObj * 3 + 1] * w;
                float oy = anchors[selObj * 3 + 2] * h;
                float rSel = M3Ui.dpF(ctx, 13f);
                pFill.setColor(0x447B6BFF);
                c.drawCircle(ox, oy, rSel, pFill);
                pStroke.setColor(0xFFFFFFFF);
                pStroke.setStrokeWidth(M3Ui.dpF(ctx, 2f));
                c.drawCircle(ox, oy, rSel, pStroke);

                int[] axColors = new int[] { 0xFFFF5A5F, 0xFF39E58C, 0xFF4DA3FF };
                String[] axLabels = new String[] { "X", "Y", "Z" };
                float tipR = M3Ui.dpF(ctx, 12.5f);
                float minL = M3Ui.dpF(ctx, 56f);
                for (int a = 0; a < 3; a++) {
                    float tx = anchors[18 + a * 2] * w;
                    float ty = anchors[18 + a * 2 + 1] * h;
                    float vx = tx - ox, vy = ty - oy;
                    float vl = (float) Math.sqrt(vx * vx + vy * vy);
                    if (vl < minL && vl > 0.5f) {
                        tx = ox + vx / vl * minL;
                        ty = oy + vy / vl * minL;
                    }
                    pAxis.setColor(axColors[a]);
                    pAxis.setStrokeWidth(M3Ui.dpF(ctx, (dragKind == a) ? 5.5f : 3f));
                    c.drawLine(ox, oy, tx, ty, pAxis);
                    pFill.setColor(axColors[a]);
                    c.drawCircle(tx, ty, tipR, pFill);
                    pStroke.setColor(0xFFFFFFFF);
                    pStroke.setStrokeWidth(M3Ui.dpF(ctx, 1.5f));
                    c.drawCircle(tx, ty, tipR, pStroke);
                    pText.setColor(0xFF101014);
                    c.drawText(axLabels[a], tx, ty + M3Ui.dpF(ctx, 4f), pText);
                }
            }
        }

        @Override
        public boolean onTouchEvent(MotionEvent ev) {
            float w = getWidth(), h = getHeight();
            if (ev.getPointerCount() >= 2) {
                float pd = dist(ev.getX(0), ev.getY(0), ev.getX(1), ev.getY(1));
                if (dragKind != 5) {
                    dragKind = 5;
                    lastPinchDist = pd;
                } else if (lastPinchDist > 10f && pd > 10f) {
                    td.scale[selObj] *= pd / lastPinchDist;
                    clampObj(selObj);
                    syncAndSave(false);
                    lastPinchDist = pd;
                }
                return true;
            }
            int act = ev.getActionMasked();
            float x = ev.getX(), y = ev.getY();
            if (act == MotionEvent.ACTION_DOWN) {
                lastX = x; lastY = y;
                dragKind = -1;
                Context ctx = getContext();
                float hitR = M3Ui.dpF(ctx, 32f);
                float minL = M3Ui.dpF(ctx, 56f);

                if (anchors[selObj * 3] > 0.5f) {
                    float ox = anchors[selObj * 3 + 1] * w;
                    float oy = anchors[selObj * 3 + 2] * h;
                    float bestD = hitR;
                    for (int a = 0; a < 3; a++) {
                        float tx = anchors[18 + a * 2] * w;
                        float ty = anchors[18 + a * 2 + 1] * h;
                        float vx = tx - ox, vy = ty - oy;
                        float vl = (float) Math.sqrt(vx * vx + vy * vy);
                        if (vl < minL && vl > 0.5f) {
                            tx = ox + vx / vl * minL;
                            ty = oy + vy / vl * minL;
                        }
                        float d = distToSeg(x, y, ox, oy, tx, ty);
                        if (d < bestD && d >= 0f && dist(x, y, ox, oy) > M3Ui.dpF(ctx, 16f)) {
                            bestD = d;
                            dragKind = a;
                        }
                    }
                    if (dragKind == -1 && dist(x, y, ox, oy) <= M3Ui.dpF(ctx, 26f)) {
                        dragKind = 3;
                    }
                }
                if (dragKind == -1) {
                    int hitObj = -1;
                    float bestObjD = M3Ui.dpF(ctx, 28f);
                    for (int i = 0; i < BrcTouchActivity.SkinTunerData.OBJ_COUNT; i++) {
                        if (i == selObj || anchors[i * 3] < 0.5f) continue;
                        float d = dist(x, y, anchors[i * 3 + 1] * w, anchors[i * 3 + 2] * h);
                        if (d < bestObjD) {
                            bestObjD = d;
                            hitObj = i;
                        }
                    }
                    if (hitObj >= 0) {
                        setSelectedObj(hitObj);
                        dragKind = 3;
                    } else {
                        dragKind = 4; // empty space = orbit camera
                    }
                }
                invalidate();
                return true;
            } else if (act == MotionEvent.ACTION_MOVE) {
                float dx = x - lastX, dy = y - lastY;
                lastX = x; lastY = y;
                if (dragKind == 4) {
                    activity.addCameraDelta(dx * 0.25f, dy * 0.25f);
                } else if (dragKind >= 0 && dragKind <= 2) {
                    if (editMode == 0 && anchors[selObj * 3] > 0.5f) {
                        float ox = anchors[selObj * 3 + 1] * w;
                        float oy = anchors[selObj * 3 + 2] * h;
                        float tx = anchors[18 + dragKind * 2] * w;
                        float ty = anchors[18 + dragKind * 2 + 1] * h;
                        float ax = tx - ox, ay = ty - oy;
                        float len = (float) Math.sqrt(ax * ax + ay * ay);
                        float minLen = M3Ui.dpF(getContext(), 32f);
                        float deltaM = (len >= 12f)
                            ? ((dx * ax + dy * ay) / (len * Math.max(len, minLen))) * 0.40f
                            : ((dragKind == 0 ? dx : -dy) * 0.0025f);
                        td.pos[selObj][dragKind] += deltaM;
                    } else if (editMode == 1) {
                        td.scale[selObj] += (dx - dy) * 0.003f;
                    } else {
                        td.rot[selObj][dragKind] += (dx - dy) * 0.45f;
                    }
                    clampObj(selObj);
                    syncAndSave(false);
                } else if (dragKind == 3) {
                    if (editMode == 0) {
                        td.pos[selObj][1] -= dy * 0.0022f;
                        td.pos[selObj][0] += dx * 0.0022f;
                    } else if (editMode == 1) {
                        td.scale[selObj] += (dx - dy) * 0.003f;
                    } else {
                        td.rot[selObj][1] += dx * 0.45f;
                        td.rot[selObj][0] += dy * 0.45f;
                    }
                    clampObj(selObj);
                    syncAndSave(false);
                }
                invalidate();
                return true;
            } else if (act == MotionEvent.ACTION_UP || act == MotionEvent.ACTION_CANCEL) {
                if (dragKind >= 0 && dragKind != 4) activity.saveSkinTunerData(skinPath, td);
                dragKind = -1;
                return true;
            }
            return true;
        }
    }

    private void openSkin3DTuner(final BrcTouchActivity.SkinItem si) {
        if (si == null || si.file == null) return;
        // Close parent Mods dialog and hide touch buttons so the full 3D scene is unobstructed
        if (activeModDlg != null) {
            try { if (activeModDlg.isShowing()) activeModDlg.dismiss(); } catch (Throwable ignored) { }
            activeModDlg = null;
        }
        final int prevVis = getVisibility();
        setVisibility(View.INVISIBLE);

        final String skinPath = si.file.getAbsolutePath();
        final BrcTouchActivity.SkinTunerData td = activity.getSkinTunerData(skinPath);
        if (td.mirror) td.syncRightFromLeftMirrored();
        activity.pushSkinTunerConfigToNative(skinPath);
        activity.setTunerGizmoActive(true, BrcTouchActivity.SkinTunerData.OBJ_MODEL);

        final Dialog dlg = new Dialog(activity);
        dlg.requestWindowFeature(Window.FEATURE_NO_TITLE);
        dlg.setCancelable(true);
        dlg.setCanceledOnTouchOutside(false);

        final FrameLayout host = new FrameLayout(activity);
        final Skin3DGizmoView gizmo = new Skin3DGizmoView(activity, skinPath, td);
        host.addView(gizmo, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        int gap = M3Ui.dp(activity, 5);
        // Compact bottom single-strip toolbar inside HorizontalScrollView
        final HorizontalScrollView barScroll = new HorizontalScrollView(activity);
        barScroll.setHorizontalScrollBarEnabled(false);
        LinearLayout bar = new LinearLayout(activity);
        bar.setOrientation(LinearLayout.HORIZONTAL);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setBackground(M3Ui.roundBg(0xB816141F, M3Ui.dpF(activity, 999f), M3Ui.dp(activity, 1), 0x33FFFFFF));
        bar.setPadding(M3Ui.dp(activity, 6), M3Ui.dp(activity, 4), M3Ui.dp(activity, 6), M3Ui.dp(activity, 4));

        final TextView[] stanceChips = new TextView[4];
        final String[] stanceLbls = new String[] { tr("Пеш", "Foot"), "BMX", tr("Скейт", "Skate"), tr("Рол", "Inline") };
        final int[] curStance = new int[] { 0 };
        for (int i = 0; i < 4; i++) {
            final int siIdx = i;
            stanceChips[i] = tunerChip(stanceLbls[i], i == 0, false, new View.OnClickListener() {
                @Override public void onClick(View v) {
                    curStance[0] = siIdx;
                    for (int k = 0; k < 4; k++) setTunerChipActive(stanceChips[k], k == siIdx);
                    activity.setSkinTunerStyle(siIdx);
                    if (siIdx == 1) gizmo.setSelectedObj(BrcTouchActivity.SkinTunerData.OBJ_BMX);
                    else if (siIdx == 2) gizmo.setSelectedObj(BrcTouchActivity.SkinTunerData.OBJ_BOARD);
                    else if (siIdx == 3) gizmo.setSelectedObj(BrcTouchActivity.SkinTunerData.OBJ_SKATE_L);
                    else gizmo.setSelectedObj(BrcTouchActivity.SkinTunerData.OBJ_MODEL);
                }
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.setMargins(0, 0, gap, 0);
            bar.addView(stanceChips[i], lp);
        }

        View sep1 = new View(activity);
        sep1.setBackgroundColor(0x44FFFFFF);
        LinearLayout.LayoutParams s1p = new LinearLayout.LayoutParams(M3Ui.dp(activity, 1), M3Ui.dp(activity, 18));
        s1p.setMargins(gap, 0, gap * 2, 0);
        bar.addView(sep1, s1p);

        final TextView[] objChips = new TextView[BrcTouchActivity.SkinTunerData.OBJ_COUNT];
        final String[] objLbls = new String[] { tr("Перс", "Char"), tr("Доска", "Board"), "BMX", "L", "R", tr("Буст", "Boost") };
        for (int i = 0; i < objChips.length; i++) {
            final int oi = i;
            objChips[i] = tunerChip(objLbls[i], i == 0, false, new View.OnClickListener() {
                @Override public void onClick(View v) { gizmo.setSelectedObj(oi); }
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.setMargins(0, 0, gap, 0);
            bar.addView(objChips[i], lp);
        }
        gizmo.setOnObjChanged(new Runnable() {
            @Override public void run() {
                int s = gizmo.getSelectedObj();
                for (int k = 0; k < objChips.length; k++) setTunerChipActive(objChips[k], k == s);
            }
        });

        View sep2 = new View(activity);
        sep2.setBackgroundColor(0x44FFFFFF);
        LinearLayout.LayoutParams s2p = new LinearLayout.LayoutParams(M3Ui.dp(activity, 1), M3Ui.dp(activity, 18));
        s2p.setMargins(gap, 0, gap * 2, 0);
        bar.addView(sep2, s2p);

        final TextView[] modeChips = new TextView[3];
        final String[] modeLbls = new String[] { tr("Двиг", "Move"), tr("Разм", "Scale"), tr("Повор", "Rot") };
        for (int i = 0; i < 3; i++) {
            final int mi = i;
            modeChips[i] = tunerChip(modeLbls[i], i == 0, false, new View.OnClickListener() {
                @Override public void onClick(View v) {
                    gizmo.setEditMode(mi);
                    for (int k = 0; k < 3; k++) setTunerChipActive(modeChips[k], k == mi);
                }
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.setMargins(0, 0, (i == 2) ? 0 : gap, 0);
            bar.addView(modeChips[i], lp);
        }

        barScroll.addView(bar);
        FrameLayout.LayoutParams bLp = new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT);
        bLp.gravity = Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL;
        bLp.setMargins(M3Ui.dp(activity, 8), 0, M3Ui.dp(activity, 8), M3Ui.dp(activity, 8));
        host.addView(barScroll, bLp);

        // Minimal top-right action cluster (Exact / Reset / Hide-bar / Done)
        LinearLayout topRight = new LinearLayout(activity);
        topRight.setOrientation(LinearLayout.HORIZONTAL);
        topRight.setGravity(Gravity.CENTER_VERTICAL);
        topRight.setBackground(M3Ui.roundBg(0xB816141F, M3Ui.dpF(activity, 999f), M3Ui.dp(activity, 1), 0x33FFFFFF));
        topRight.setPadding(M3Ui.dp(activity, 5), M3Ui.dp(activity, 4), M3Ui.dp(activity, 5), M3Ui.dp(activity, 4));

        TextView exactBtn = tunerChip(tr("Точно", "Exact"), false, false, new View.OnClickListener() {
            @Override public void onClick(View v) { openSkin3DSliderDrawer(skinPath, si.label, td, gizmo); }
        });
        LinearLayout.LayoutParams ep = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        ep.setMargins(0, 0, gap, 0);
        topRight.addView(exactBtn, ep);

        TextView rstBtn = tunerChip(tr("Сброс", "Reset"), false, false, new View.OnClickListener() {
            @Override public void onClick(View v) {
                int s = gizmo.getSelectedObj();
                td.resetObj(s);
                if (td.mirror && s == BrcTouchActivity.SkinTunerData.OBJ_SKATE_L) td.resetObj(BrcTouchActivity.SkinTunerData.OBJ_SKATE_R);
                if (td.mirror && s == BrcTouchActivity.SkinTunerData.OBJ_SKATE_R) td.resetObj(BrcTouchActivity.SkinTunerData.OBJ_SKATE_L);
                if (s == BrcTouchActivity.SkinTunerData.OBJ_BOOST) activity.setSkinBoostOffsets(skinPath, 0f, 0f);
                activity.saveSkinTunerData(skinPath, td);
            }
        });
        LinearLayout.LayoutParams rp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        rp.setMargins(0, 0, gap, 0);
        topRight.addView(rstBtn, rp);

        final boolean[] barVisible = new boolean[] { true };
        final TextView foldBtn = tunerChip("▾", false, false, null);
        foldBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) {
                barVisible[0] = !barVisible[0];
                barScroll.setVisibility(barVisible[0] ? View.VISIBLE : View.GONE);
                foldBtn.setText(barVisible[0] ? "▾" : "▴");
            }
        });
        LinearLayout.LayoutParams fp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        fp.setMargins(0, 0, gap, 0);
        topRight.addView(foldBtn, fp);

        TextView doneBtn = tunerChip(tr("Готово", "Done"), false, true, new View.OnClickListener() {
            @Override public void onClick(View v) { dlg.dismiss(); }
        });
        topRight.addView(doneBtn);

        FrameLayout.LayoutParams trLp = new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT);
        trLp.gravity = Gravity.TOP | Gravity.END;
        trLp.setMargins(0, M3Ui.dp(activity, 6), M3Ui.dp(activity, 8), 0);
        host.addView(topRight, trLp);

        dlg.setOnDismissListener(new DialogInterface.OnDismissListener() {
            @Override public void onDismiss(DialogInterface d) {
                gizmo.stop();
                setVisibility(prevVis);
            }
        });
        dlg.setContentView(host);
        Window w = dlg.getWindow();
        if (w != null) {
            w.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            w.clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
            w.setLayout(WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT);
        }
        dlg.show();
    }

    private void openSkin3DSliderDrawer(final String skinPath, final String label, final BrcTouchActivity.SkinTunerData td, final Skin3DGizmoView gizmo) {
        final Dialog dlg = new Dialog(activity);
        dlg.requestWindowFeature(Window.FEATURE_NO_TITLE);
        final LinearLayout root = new LinearLayout(activity);
        root.setOrientation(LinearLayout.VERTICAL);
        float rad = M3Ui.dpF(activity, 16f);
        root.setBackground(M3Ui.radiiBg(0xD816141F, new float[] { rad, rad, 0f, 0f, 0f, 0f, rad, rad }, M3Ui.dp(activity, 1), M3Ui.OUTLINE_SUBTLE));
        int hp = M3Ui.dp(activity, 10);
        root.setPadding(hp, M3Ui.dp(activity, 8), hp, M3Ui.dp(activity, 8));

        final int[] curObj = new int[] { gizmo.getSelectedObj() };
        LinearLayout hdr = new LinearLayout(activity);
        hdr.setOrientation(LinearLayout.HORIZONTAL);
        hdr.setGravity(Gravity.CENTER_VERTICAL);
        TextView tTv = M3Ui.bodyText(activity, label);
        tTv.setTypeface(M3Ui.TF_BOLD);
        tTv.setSingleLine(true);
        hdr.addView(tTv, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        TextView okBtn = tunerChip("OK", false, true, new View.OnClickListener() {
            @Override public void onClick(View v) { dlg.dismiss(); }
        });
        hdr.addView(okBtn);
        root.addView(hdr, M3Ui.matchWrap(0, M3Ui.dp(activity, 6)));

        HorizontalScrollView objScroll = new HorizontalScrollView(activity);
        objScroll.setHorizontalScrollBarEnabled(false);
        LinearLayout objRow = new LinearLayout(activity);
        objRow.setOrientation(LinearLayout.HORIZONTAL);
        final TextView[] objChips = new TextView[BrcTouchActivity.SkinTunerData.OBJ_COUNT];
        final String[] objLbls = new String[] { tr("Перс", "Char"), tr("Доска", "Board"), "BMX", "L", "R", tr("Буст", "Boost") };
        final Runnable[] rebuildRef = new Runnable[1];
        for (int i = 0; i < objChips.length; i++) {
            final int oi = i;
            objChips[i] = tunerChip(objLbls[i], i == curObj[0], false, new View.OnClickListener() {
                @Override public void onClick(View v) {
                    curObj[0] = oi;
                    for (int k = 0; k < objChips.length; k++) setTunerChipActive(objChips[k], k == oi);
                    rebuildRef[0].run();
                }
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.setMargins(0, 0, M3Ui.dp(activity, 4), 0);
            objRow.addView(objChips[i], lp);
        }
        objScroll.addView(objRow);
        root.addView(objScroll, M3Ui.matchWrap(0, M3Ui.dp(activity, 6)));

        final ScrollView scroll = new ScrollView(activity);
        scroll.setLayoutParams(new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));
        final LinearLayout body = new LinearLayout(activity);
        body.setOrientation(LinearLayout.VERTICAL);
        scroll.addView(body);
        root.addView(scroll);

        final Runnable saveAll = new Runnable() {
            @Override public void run() {
                if (td.mirror && curObj[0] == BrcTouchActivity.SkinTunerData.OBJ_SKATE_L) td.syncRightFromLeftMirrored();
                else if (td.mirror && curObj[0] == BrcTouchActivity.SkinTunerData.OBJ_SKATE_R) td.syncLeftFromRightMirrored();
                activity.saveSkinTunerData(skinPath, td);
            }
        };
        rebuildRef[0] = new Runnable() {
            @Override public void run() {
                body.removeAllViews();
                final int idx = curObj[0];
                gizmo.setSelectedObj(idx);
                if (idx == BrcTouchActivity.SkinTunerData.OBJ_SKATE_L || idx == BrcTouchActivity.SkinTunerData.OBJ_SKATE_R) {
                    M3Ui.SwitchRow mirSw = new M3Ui.SwitchRow(activity, tr("Зеркально L = R", "Mirror L = R"), null, td.mirror);
                    mirSw.setOnCheckedChangeListener(new M3Ui.OnCheckedListener() {
                        @Override public void onCheckedChanged(M3Ui.SwitchRow row, boolean isChecked) {
                            td.mirror = isChecked;
                            saveAll.run();
                        }
                    });
                    body.addView(mirSw);
                }
                float lim = (idx == 0 || idx == 2) ? 1.50f : 0.80f;
                addTunerSlider(body, "Pos X", -lim, lim, 0.005f, td.pos[idx][0], " м", new TunerFloatCb() {
                    @Override public void onVal(float v) { td.pos[idx][0] = v; saveAll.run(); }
                });
                addTunerSlider(body, tr("Высота Y", "Height Y"), -lim, lim, 0.005f, td.pos[idx][1], " м", new TunerFloatCb() {
                    @Override public void onVal(float v) { td.pos[idx][1] = v; saveAll.run(); }
                });
                addTunerSlider(body, "Pos Z", -lim, lim, 0.005f, td.pos[idx][2], " м", new TunerFloatCb() {
                    @Override public void onVal(float v) { td.pos[idx][2] = v; saveAll.run(); }
                });
                addTunerSlider(body, tr("Размер", "Scale"), 0.35f, 2.50f, 0.01f, td.scale[idx], "x", new TunerFloatCb() {
                    @Override public void onVal(float v) { td.scale[idx] = v; saveAll.run(); }
                });
                addTunerSlider(body, "Pitch X", -180f, 180f, 1f, td.rot[idx][0], "°", new TunerFloatCb() {
                    @Override public void onVal(float v) { td.rot[idx][0] = v; saveAll.run(); }
                });
                addTunerSlider(body, "Yaw Y", -180f, 180f, 1f, td.rot[idx][1], "°", new TunerFloatCb() {
                    @Override public void onVal(float v) { td.rot[idx][1] = v; saveAll.run(); }
                });
                addTunerSlider(body, "Roll Z", -180f, 180f, 1f, td.rot[idx][2], "°", new TunerFloatCb() {
                    @Override public void onVal(float v) { td.rot[idx][2] = v; saveAll.run(); }
                });
            }
        };
        rebuildRef[0].run();

        dlg.setContentView(root);
        Window w = dlg.getWindow();
        if (w != null) {
            w.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            w.clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
            w.setGravity(Gravity.END);
            w.setLayout(M3Ui.dp(activity, 265), WindowManager.LayoutParams.MATCH_PARENT);
        }
        dlg.show();
    }

    private interface TunerFloatCb {
        void onVal(float v);
    }

    private void addTunerSlider(LinearLayout parent, final String label, final float minV, final float maxV, final float step, float curV, final String unit, final TunerFloatCb cb) {
        final int maxProg = Math.max(1, Math.round((maxV - minV) / step));
        final int initProg = clampInt(Math.round((curV - minV) / step), 0, maxProg);
        final String fmt = (step >= 1f) ? "%s: %+.0f%s" : (step >= 0.01f ? "%s: %.2f%s" : "%s: %+.3f%s");
        final float initDisp = minV + initProg * step;
        final M3Ui.SliderHolder h = M3Ui.sliderCard(activity, String.format(Locale.US, fmt, label, initDisp, unit), maxProg, initProg, null);
        h.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int p, boolean u) {
                float v = minV + p * step;
                if (Math.abs(v) < step * 0.25f && minV < 0f && maxV > 0f) v = 0f;
                h.label.setText(String.format(Locale.US, fmt, label, v, unit));
                if (u) cb.onVal(v);
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) {
                float v = minV + sb.getProgress() * step;
                if (Math.abs(v) < step * 0.25f && minV < 0f && maxV > 0f) v = 0f;
                cb.onVal(v);
            }
        });
        parent.addView(h.card);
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
        final String[] shortStyleNames = new String[] {
            tr("Пешком", "On Foot"), "BMX", tr("Скейт", "Skateboard"), tr("Ролики", "Skates"), tr("Спец-скейт", "Special")
        };
        final String[] bindCharNames = new String[27];
        bindCharNames[0] = tr("Отдельный слот (не заменяет)", "Standalone slot (no replace)");
        for (int i = 0; i < 26; i++) bindCharNames[i + 1] = charNames[i + 1];

        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);

        final Dialog[] skinDlgRef = new Dialog[1];
        final List<BrcTouchActivity.SkinItem> skins = activity.listSkinItems();
        final String activePath = activity.getActiveSkinPath();
        BrcTouchActivity.SkinItem activeItem = null;
        for (BrcTouchActivity.SkinItem si : skins) {
            if (si.file != null && si.file.getAbsolutePath().equals(activePath)) {
                activeItem = si;
                break;
            }
        }

        int diag = activity.getSkinDiag();
        String skinErr = activity.getSkinError();
        final BrcTouchActivity.SkinItem fActiveItem = activeItem;
        final TextView statusPillTv = M3Ui.statusPill(activity, "", false);
        final TextView[] activeMetaTvRef = new TextView[1];
        final String[] activeBaseMetaRef = new String[1];
        if (activeItem != null) {
            boolean ok0 = ((diag & 4) != 0) || ((diag & 24) != 0);
            StringBuilder st0 = new StringBuilder();
            st0.append(tr("Активен: ", "Active: ")).append(activeItem.label);
            if (diag == 0) {
                st0.append(" • ").append(tr("ожидание загрузки уровня", "waiting for stage load"));
            } else if (diag == 1) {
                st0.append(" • ").append(tr("загрузка скина...", "loading skin..."));
            } else {
                if ((diag & 4) != 0) st0.append(" • 3D");
                if ((diag & 32) != 0) st0.append(" • ").append(tr("Материалы", "Materials"));
                if ((diag & 64) != 0) st0.append(" • ").append(tr("Анимация", "Anim"));
                if ((diag & 128) != 0) st0.append(" • ").append(tr("Пропы", "Props"));
                if ((diag & 256) != 0) st0.append(" • !Syms");
                if ((diag & 512) != 0) st0.append(" • !Load");
                if ((diag & 1024) != 0) st0.append(" • !Prefab");
                if ((diag & 2048) != 0) st0.append(" • !Inst");
                if ((diag & 4096) != 0) st0.append(" • !CV");
                if (!ok0 && (diag & (256 | 512 | 1024 | 2048 | 4096)) == 0 && (diag & 2) == 0) st0.append(" • ").append(tr("ошибка бандла", "bundle error"));
                if (!ok0 && skinErr != null && !skinErr.isEmpty()) st0.append(" (").append(skinErr).append(")");
            }
            statusPillTv.setText(st0.toString());
            statusPillTv.setTextColor(ok0 ? M3Ui.SUCCESS : M3Ui.onPrimaryContainerColor(activity));
            statusPillTv.setBackground(M3Ui.roundBg(ok0 ? M3Ui.SUCCESS_CONTAINER : M3Ui.primaryContainerColor(activity), M3Ui.dpF(activity, 999f), M3Ui.dp(activity, 1), ok0 ? 0x448BE2A6 : 0x33FFFFFF));
        } else {
            statusPillTv.setText(tr("Стандартный персонаж (скин не выбран)", "Default character (no custom skin)"));
        }
        layout.addView(statusPillTv);

        if (fActiveItem != null) {
            TextView open3dBtn = M3Ui.pillButton(
                activity,
                tr("3D настройка префаба (Модель / Ролики / Буст)", "3D Prefab Tuner (Model / Skates / Boost)"),
                M3Ui.BTN_PRIMARY,
                new View.OnClickListener() {
                    @Override public void onClick(View v) {
                        if (skinDlgRef[0] != null) skinDlgRef[0].dismiss();
                        openSkin3DTuner(fActiveItem);
                    }
                }
            );
            layout.addView(open3dBtn, M3Ui.matchWrap(M3Ui.dp(activity, 8), M3Ui.dp(activity, 4)));
        }

        if (!skins.isEmpty()) {
            HorizontalScrollView slotScroll = new HorizontalScrollView(activity);
            slotScroll.setHorizontalScrollBarEnabled(false);
            slotScroll.setLayoutParams(M3Ui.matchWrap(M3Ui.dp(activity, 4), M3Ui.dp(activity, 4)));
            LinearLayout slotRow = new LinearLayout(activity);
            slotRow.setOrientation(LinearLayout.HORIZONTAL);
            for (int siIdx = 0; siIdx < skins.size(); siIdx++) {
                final BrcTouchActivity.SkinItem slotItem = skins.get(siIdx);
                final boolean isSlotAct = (slotItem.file != null && slotItem.file.getAbsolutePath().equals(activePath));
                TextView chip = M3Ui.pillButton(
                    activity,
                    (isSlotAct ? "✓ " : "★ ") + slotItem.label,
                    isSlotAct ? M3Ui.BTN_PRIMARY : M3Ui.BTN_TONAL,
                    new View.OnClickListener() {
                        @Override public void onClick(View v) {
                            activity.activateSkinItem(slotItem, slotItem.selectedOutfit, activity.isSkinApplyDefaultStyle());
                            if (skinDlgRef[0] != null) skinDlgRef[0].dismiss();
                            showCharacterSkinDialog();
                        }
                    }
                );
                LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                clp.setMargins(0, 0, M3Ui.dp(activity, 6), 0);
                slotRow.addView(chip, clp);
            }
            slotScroll.addView(slotRow);
            layout.addView(slotScroll);
        }

        layout.addView(M3Ui.sectionHeader(activity, tr("CrewBoom 3D скины (.cbb / .zip)", "CrewBoom 3D Skins (.cbb / .zip)")));

        final M3Ui.SwitchRow applyStyleSw = new M3Ui.SwitchRow(
            activity,
            tr("Применять стиль скина по умолчанию", "Apply skin default movestyle"),
            tr("Авто-смена скейта/BMX/роликов при выборе скина", "Auto-switch skate/BMX/inlines when selecting skin"),
            activity.isSkinApplyDefaultStyle()
        );
        applyStyleSw.setOnCheckedChangeListener(new M3Ui.OnCheckedListener() {
            @Override public void onCheckedChanged(M3Ui.SwitchRow row, boolean isChecked) {
                activity.setSkinApplyDefaultStyle(isChecked);
            }
        });
        layout.addView(applyStyleSw);

        final M3Ui.SwitchRow hideBoostSw = new M3Ui.SwitchRow(
            activity,
            tr("Скрыть весь эффект буста (линия и вспышки)", "Hide all boost VFX (trail & bursts)"),
            tr("Прячет и полосу следа, и вспышки огня (искры на гринде остаются)", "Hides both trail line and flame bursts (grind sparks stay)"),
            activity.isHideBoostVfx()
        );
        hideBoostSw.setOnCheckedChangeListener(new M3Ui.OnCheckedListener() {
            @Override public void onCheckedChanged(M3Ui.SwitchRow row, boolean isChecked) {
                activity.setHideBoostVfx(isChecked);
            }
        });
        layout.addView(hideBoostSw);

        final M3Ui.SwitchRow hideBoostBurstSw = new M3Ui.SwitchRow(
            activity,
            tr("Скрыть только вспышки буста (огонь)", "Hide boost bursts only (flame/spikes)"),
            tr("Убирает конус/шар огня на спине, оставляя линию следа", "Hides the spiky back flame/burst while keeping the trail line"),
            activity.isHideBoostBurst()
        );
        hideBoostBurstSw.setOnCheckedChangeListener(new M3Ui.OnCheckedListener() {
            @Override public void onCheckedChanged(M3Ui.SwitchRow row, boolean isChecked) {
                activity.setHideBoostBurst(isChecked);
            }
        });
        layout.addView(hideBoostBurstSw);

        if (activePath != null && !activePath.isEmpty()) {
            final float curBy = activity.getSkinBoostOffsetY(activePath);
            final float curBz = activity.getSkinBoostOffsetZ(activePath);
            final int initByProg = clampInt(Math.round((curBy + 0.60f) * 100f), 0, 120);
            final int initBzProg = clampInt(Math.round((curBz + 0.50f) * 100f), 0, 100);
            final M3Ui.SliderHolder byH = M3Ui.sliderCard(
                activity,
                String.format(Locale.US, tr("Высота эффекта буста (Y): %+.2f м", "Boostpack Height (Y): %+.2f m"), (initByProg - 60) / 100f),
                120, initByProg, null
            );
            final M3Ui.SliderHolder bzH = M3Ui.sliderCard(
                activity,
                String.format(Locale.US, tr("Отступ от спины (Z): %+.2f м", "Back Distance (Z): %+.2f m"), (initBzProg - 50) / 100f),
                100, initBzProg, null
            );
            byH.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
                @Override public void onProgressChanged(M3Ui.SliderView sb, int p, boolean u) {
                    float oy = (p - 60) / 100f;
                    float oz = (bzH.slider.getProgress() - 50) / 100f;
                    byH.label.setText(String.format(Locale.US, tr("Высота эффекта буста (Y): %+.2f м", "Boostpack Height (Y): %+.2f m"), oy));
                    if (u) activity.setSkinBoostOffsets(activePath, oy, oz);
                }
                @Override public void onStopTrackingTouch(M3Ui.SliderView sb) {
                    activity.setSkinBoostOffsets(activePath, (byH.slider.getProgress() - 60) / 100f, (bzH.slider.getProgress() - 50) / 100f);
                }
            });
            bzH.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
                @Override public void onProgressChanged(M3Ui.SliderView sb, int p, boolean u) {
                    float oy = (byH.slider.getProgress() - 60) / 100f;
                    float oz = (p - 50) / 100f;
                    bzH.label.setText(String.format(Locale.US, tr("Отступ от спины (Z): %+.2f м", "Back Distance (Z): %+.2f m"), oz));
                    if (u) activity.setSkinBoostOffsets(activePath, oy, oz);
                }
                @Override public void onStopTrackingTouch(M3Ui.SliderView sb) {
                    activity.setSkinBoostOffsets(activePath, (byH.slider.getProgress() - 60) / 100f, (bzH.slider.getProgress() - 50) / 100f);
                }
            });
            layout.addView(byH.card);
            layout.addView(bzH.card);
            TextView rstBoostBtn = M3Ui.pillButton(activity, tr("Сброс позиции эффекта (Авто)", "Reset Boostpack Offset (Auto)"), M3Ui.BTN_OUTLINED, new View.OnClickListener() {
                @Override public void onClick(View v) {
                    byH.slider.setProgress(60);
                    bzH.slider.setProgress(50);
                    byH.label.setText(String.format(Locale.US, tr("Высота эффекта буста (Y): %+.2f м", "Boostpack Height (Y): %+.2f m"), 0f));
                    bzH.label.setText(String.format(Locale.US, tr("Отступ от спины (Z): %+.2f м", "Back Distance (Z): %+.2f m"), 0f));
                    activity.setSkinBoostOffsets(activePath, 0f, 0f);
                }
            });
            layout.addView(rstBoostBtn, M3Ui.matchWrap(0, M3Ui.dp(activity, 6)));
        }

        LinearLayout topBtns = new LinearLayout(activity);
        topBtns.setOrientation(LinearLayout.HORIZONTAL);
        topBtns.setLayoutParams(M3Ui.matchWrap(0, M3Ui.dp(activity, 10)));
        TextView impSkinBtn = M3Ui.pillButton(activity, tr("+ Импорт (.cbb/.zip)", "+ Import (.cbb/.zip)"), M3Ui.BTN_PRIMARY, new View.OnClickListener() {
            @Override public void onClick(View v) {
                if (skinDlgRef[0] != null) skinDlgRef[0].dismiss();
                activity.launchSkinImport();
            }
        });
        LinearLayout.LayoutParams bl1 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        bl1.setMargins(0, 0, M3Ui.dp(activity, 8), 0);
        topBtns.addView(impSkinBtn, bl1);

        TextView rstSkinBtn = M3Ui.pillButton(activity, tr("Сброс скина", "Reset Skin"), M3Ui.BTN_DANGER, new View.OnClickListener() {
            @Override public void onClick(View v) {
                activity.clearCustomSkin();
                if (skinDlgRef[0] != null) skinDlgRef[0].dismiss();
                showCharacterSkinDialog();
            }
        });
        topBtns.addView(rstSkinBtn, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        layout.addView(topBtns);

        LinearLayout diagRow = new LinearLayout(activity);
        diagRow.setOrientation(LinearLayout.HORIZONTAL);
        diagRow.setLayoutParams(M3Ui.matchWrap(0, M3Ui.dp(activity, 10)));
        final boolean recNow = activity.isDiagRecording();
        TextView recToggleBtn = M3Ui.pillButton(
            activity,
            recNow ? tr("■ Стоп лог (идёт запись)", "■ Stop Log (recording)") : tr("● Запись лога (REC)", "● Record Log (REC)"),
            recNow ? M3Ui.BTN_DANGER : M3Ui.BTN_TONAL,
            new View.OnClickListener() {
                @Override public void onClick(View v) {
                    activity.toggleDiagRecording();
                    if (skinDlgRef[0] != null) skinDlgRef[0].dismiss();
                    showCharacterSkinDialog();
                }
            }
        );
        LinearLayout.LayoutParams dl1 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.35f);
        dl1.setMargins(0, 0, M3Ui.dp(activity, 8), 0);
        diagRow.addView(recToggleBtn, dl1);

        TextView expLogBtn = M3Ui.pillButton(
            activity,
            tr("Экспорт .log", "Export .log"),
            M3Ui.BTN_OUTLINED,
            new View.OnClickListener() {
                @Override public void onClick(View v) { activity.launchDiagExport(); }
            }
        );
        diagRow.addView(expLogBtn, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        layout.addView(diagRow);

        if (skins.isEmpty()) {
            LinearLayout emptyCard = M3Ui.card(activity);
            emptyCard.addView(M3Ui.captionText(activity, tr("Нет импортированных CrewBoom-скинов. Нажмите «+ Импорт (.cbb/.zip)».", "No CrewBoom skins imported. Tap \"+ Import (.cbb/.zip)\".")));
            layout.addView(emptyCard);
        } else {
            for (int i = 0; i < skins.size(); i++) {
                final BrcTouchActivity.SkinItem si = skins.get(i);
                final boolean isAct = (si.file != null && si.file.getAbsolutePath().equals(activePath));
                LinearLayout card = M3Ui.card(activity);

                TextView titleTv = M3Ui.bodyText(activity, si.label);
                titleTv.setTypeface(M3Ui.TF_BOLD);
                titleTv.setPadding(0, 0, 0, M3Ui.dp(activity, 2));
                card.addView(titleTv);

                int initPick = (si.targetChar >= 0 && si.targetChar < 26) ? (si.targetChar + 1) : 0;
                StringBuilder meta = new StringBuilder();
                meta.append(tr("Слот: ", "Slot: ")).append(bindCharNames[initPick]);
                if (si.defaultMovestyle >= 0 && si.defaultMovestyle < shortStyleNames.length) {
                    meta.append(" • ").append(shortStyleNames[si.defaultMovestyle]);
                }
                if (si.decodedTextures > 0) {
                    meta.append(" • ").append(si.decodedTextures).append(" tex");
                }
                if (si.unsupportedTextures > 0) {
                    meta.append(" (").append(si.unsupportedTextures).append(" !fmt)");
                }
                boolean isBundleChk = (si.file != null && si.file.getName().toLowerCase(Locale.US).endsWith(".bundle"));
                if (isBundleChk && si.manifestVer < 2) {
                    meta.append(tr(" • !v1 (переимпорт)", " • !v1 (reimport)"));
                }
                final String baseMetaStr = meta.toString();
                if (isAct) {
                    if ((diag & 4) != 0 || (diag & 24) != 0) meta.append(" • 3D OK");
                    else if (diag == 0) meta.append(tr(" • ожидание уровня", " • waiting stage"));
                    else if (diag == 1) meta.append(tr(" • загрузка...", " • loading..."));
                    else {
                        if ((diag & 256) != 0) meta.append(" • !Syms");
                        if ((diag & 512) != 0) meta.append(" • !Load");
                        if ((diag & 1024) != 0) meta.append(" • !Prefab");
                        if ((diag & 2048) != 0) meta.append(" • !Inst");
                        if ((diag & 4096) != 0) meta.append(" • !CV");
                        if ((diag & (256 | 512 | 1024 | 2048 | 4096)) == 0) meta.append(" • diag=").append(diag);
                        if (skinErr != null && !skinErr.isEmpty()) meta.append(" (").append(skinErr).append(")");
                    }
                }
                TextView metaTv = M3Ui.captionText(activity, meta.toString());
                if (isAct) {
                    activeMetaTvRef[0] = metaTv;
                    activeBaseMetaRef[0] = baseMetaStr;
                }
                metaTv.setPadding(0, 0, 0, M3Ui.dp(activity, 8));
                card.addView(metaTv);

                final M3Ui.PickerRow bindPick = new M3Ui.PickerRow(
                    activity,
                    tr("Режим слота", "Slot mode"),
                    bindCharNames,
                    initPick
                );
                bindPick.setOnSelectedListener(new M3Ui.OnPickerSelectListener() {
                    @Override public void onSelected(M3Ui.PickerRow p, int pos) {
                        int newTc = pos - 1;
                        if (newTc != si.targetChar) {
                            activity.setSkinTargetChar(si, newTc);
                            if (isAct) {
                                activity.activateSkinItem(si, si.selectedOutfit, applyStyleSw.isChecked());
                            }
                        }
                    }
                });

                boolean isBundle = (si.file != null && si.file.getName().toLowerCase(Locale.US).endsWith(".bundle"));
                if (isBundle) {
                    int nOutfits = (si.outfitCount > 0) ? Math.min(4, si.outfitCount) : 4;
                    String[] oLabels = new String[nOutfits];
                    for (int oi = 0; oi < nOutfits; oi++) {
                        String nm = (si.outfitNames != null && oi < si.outfitNames.length) ? si.outfitNames[oi] : "";
                        oLabels[oi] = (nm != null && !nm.isEmpty()) ? nm : String.valueOf(oi + 1);
                    }
                    M3Ui.SegmentedGroup outfitSeg = new M3Ui.SegmentedGroup(activity, oLabels);
                    outfitSeg.setSelectedIndex(Math.max(0, Math.min(nOutfits - 1, si.selectedOutfit)));
                    outfitSeg.setOnSegmentListener(new M3Ui.OnSegmentListener() {
                        @Override public void onSegmentSelected(int index) {
                            si.targetChar = bindPick.getSelectedItemPosition() - 1;
                            activity.setSkinOutfit(si, index);
                            if (!isAct) {
                                if (skinDlgRef[0] != null) skinDlgRef[0].dismiss();
                                showCharacterSkinDialog();
                            }
                        }
                    });
                    card.addView(outfitSeg);
                }

                card.addView(bindPick);

                LinearLayout rowBtns = new LinearLayout(activity);
                rowBtns.setOrientation(LinearLayout.HORIZONTAL);
                TextView actBtn = M3Ui.pillButton(
                    activity,
                    isAct ? (tr("✓ Активен: ", "✓ Active: ") + si.label) : (tr("Выбрать: ", "Select: ") + si.label),
                    isAct ? M3Ui.BTN_PRIMARY : M3Ui.BTN_TONAL,
                    new View.OnClickListener() {
                        @Override public void onClick(View v) {
                            si.targetChar = bindPick.getSelectedItemPosition() - 1;
                            activity.setSkinTargetChar(si, si.targetChar);
                            activity.activateSkinItem(si, si.selectedOutfit, applyStyleSw.isChecked());
                            Toast.makeText(activity, tr("Скин применён: ", "Skin applied: ") + si.label, Toast.LENGTH_SHORT).show();
                            if (skinDlgRef[0] != null) skinDlgRef[0].dismiss();
                            showCharacterSkinDialog();
                        }
                    }
                );
                LinearLayout.LayoutParams alp = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
                alp.setMargins(0, 0, M3Ui.dp(activity, 6), 0);
                rowBtns.addView(actBtn, alp);

                TextView tune3dBtn = M3Ui.pillButton(activity, "3D", M3Ui.BTN_OUTLINED, new View.OnClickListener() {
                    @Override public void onClick(View v) {
                        si.targetChar = bindPick.getSelectedItemPosition() - 1;
                        activity.setSkinTargetChar(si, si.targetChar);
                        if (!isAct) {
                            activity.activateSkinItem(si, si.selectedOutfit, applyStyleSw.isChecked());
                        }
                        if (skinDlgRef[0] != null) skinDlgRef[0].dismiss();
                        openSkin3DTuner(si);
                    }
                });
                LinearLayout.LayoutParams t3lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                t3lp.setMargins(0, 0, M3Ui.dp(activity, 6), 0);
                rowBtns.addView(tune3dBtn, t3lp);

                TextView delBtn = M3Ui.pillButton(activity, "✕", M3Ui.BTN_DANGER, new View.OnClickListener() {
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

        layout.addView(M3Ui.sectionHeader(activity, tr("Быстрая смена персонажа / стиля вручную", "Quick manual character / style switch")));
        LinearLayout manualCard = M3Ui.card(activity);
        final M3Ui.PickerRow charPick = new M3Ui.PickerRow(activity, tr("Персонаж", "Character"), charNames, 0);
        manualCard.addView(charPick);
        final M3Ui.PickerRow outfitPick = new M3Ui.PickerRow(activity, tr("Костюм", "Outfit"), outfitNames, 0);
        manualCard.addView(outfitPick);
        final M3Ui.PickerRow stylePick = new M3Ui.PickerRow(activity, tr("Стиль передвижения", "Movement style"), styleNames, 0);
        manualCard.addView(stylePick);

        TextView applyCharBtn = M3Ui.pillButton(activity, tr("Применить персонажа / стиль", "Apply Character / Style"), M3Ui.BTN_PRIMARY, new View.OnClickListener() {
            @Override public void onClick(View v) {
                int cId = charPick.getSelectedItemPosition() - 1;
                int oId = outfitPick.getSelectedItemPosition();
                int sId = stylePick.getSelectedItemPosition() - 1;
                activity.setPlayerLook(cId, oId, sId);
                if (cId >= 0) {
                    if (skinDlgRef[0] != null) skinDlgRef[0].dismiss();
                    showCharacterSkinDialog();
                }
            }
        });
        applyCharBtn.setLayoutParams(M3Ui.matchWrap(M3Ui.dp(activity, 4), 0));
        manualCard.addView(applyCharBtn);
        layout.addView(manualCard);

        skinDlgRef[0] = new M3Ui.M3DialogBuilder(activity)
            .setTitle(tr("Персонажи и CrewBoom Скины", "Characters & CrewBoom Skins"))
            .setView(layout)
            .setNegativeButton(tr("Закрыть", "Close"), null)
            .create();
        if (fActiveItem != null) {
            final Handler diagH = new Handler(Looper.getMainLooper());
            final boolean[] aliveFlg = new boolean[] { true };
            final Runnable diagTick = new Runnable() {
                @Override public void run() {
                    if (!aliveFlg[0]) return;
                    int d = activity.getSkinDiag();
                    String er = activity.getSkinError();
                    boolean ok = ((d & 4) != 0) || ((d & 24) != 0);
                    StringBuilder st = new StringBuilder();
                    st.append(tr("Активен: ", "Active: ")).append(fActiveItem.label);
                    if (d == 0) st.append(" • ").append(tr("ожидание загрузки уровня", "waiting for stage load"));
                    else if (d == 1) st.append(" • ").append(tr("загрузка скина...", "loading skin..."));
                    else {
                        if ((d & 4) != 0) st.append(" • 3D");
                        if ((d & 32) != 0) st.append(" • ").append(tr("Материалы", "Materials"));
                        if ((d & 64) != 0) st.append(" • ").append(tr("Анимация", "Anim"));
                        if ((d & 128) != 0) st.append(" • ").append(tr("Пропы", "Props"));
                        if ((d & 256) != 0) st.append(" • !Syms");
                        if ((d & 512) != 0) st.append(" • !Load");
                        if ((d & 1024) != 0) st.append(" • !Prefab");
                        if ((d & 2048) != 0) st.append(" • !Inst");
                        if ((d & 4096) != 0) st.append(" • !CV");
                        if (!ok && (d & (256 | 512 | 1024 | 2048 | 4096)) == 0 && (d & 2) == 0) st.append(" • ").append(tr("ошибка бандла", "bundle error"));
                        if (!ok && er != null && !er.isEmpty()) st.append(" (").append(er).append(")");
                    }
                    statusPillTv.setText(st.toString());
                    statusPillTv.setTextColor(ok ? M3Ui.SUCCESS : M3Ui.onPrimaryContainerColor(activity));
                    statusPillTv.setBackground(M3Ui.roundBg(ok ? M3Ui.SUCCESS_CONTAINER : M3Ui.primaryContainerColor(activity), M3Ui.dpF(activity, 999f), M3Ui.dp(activity, 1), ok ? 0x448BE2A6 : 0x33FFFFFF));
                    if (activeMetaTvRef[0] != null && activeBaseMetaRef[0] != null) {
                        StringBuilder mb = new StringBuilder(activeBaseMetaRef[0]);
                        if (ok) mb.append(" • 3D OK");
                        else if (d == 0) mb.append(tr(" • ожидание уровня", " • waiting stage"));
                        else if (d == 1) mb.append(tr(" • загрузка...", " • loading..."));
                        else {
                            if ((d & 256) != 0) mb.append(" • !Syms");
                            if ((d & 512) != 0) mb.append(" • !Load");
                            if ((d & 1024) != 0) mb.append(" • !Prefab");
                            if ((d & 2048) != 0) mb.append(" • !Inst");
                            if ((d & 4096) != 0) mb.append(" • !CV");
                            if ((d & (256 | 512 | 1024 | 2048 | 4096)) == 0) mb.append(" • diag=").append(d);
                            if (er != null && !er.isEmpty()) mb.append(" (").append(er).append(")");
                        }
                        activeMetaTvRef[0].setText(mb.toString());
                    }
                    diagH.postDelayed(this, 250L);
                }
            };
            skinDlgRef[0].setOnDismissListener(new DialogInterface.OnDismissListener() {
                @Override public void onDismiss(DialogInterface dialog) {
                    aliveFlg[0] = false;
                    diagH.removeCallbacks(diagTick);
                }
            });
            diagH.postDelayed(diagTick, 250L);
        }
        skinDlgRef[0].show();
    }

    private void showModDialog() {
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);

        int mCount = activity.listCustomMusicFiles().size();
        layout.addView(M3Ui.categoryTile(
            activity,
            tr("Своя музыка", "Custom Music"),
            ".mp3 / .ogg / .wav",
            String.valueOf(mCount),
            new View.OnClickListener() { @Override public void onClick(View v) { showMusicModsDialog(); } }
        ));

        int pCount = activity.loadModRegistry().size();
        layout.addView(M3Ui.categoryTile(
            activity,
            tr("Моды ассетов и плагины", "Asset Mods & Plugins"),
            ".zip / Bundle / .so",
            String.valueOf(pCount),
            new View.OnClickListener() { @Override public void onClick(View v) { showBundleModsDialog(); } }
        ));

        int sCount = activity.listSkinItems().size();
        layout.addView(M3Ui.categoryTile(
            activity,
            tr("Персонажи, стили и скины", "Characters, Styles & Skins"),
            ".cbb / 3D / PNG",
            String.valueOf(sCount),
            new View.OnClickListener() { @Override public void onClick(View v) { showCharacterSkinDialog(); } }
        ));

        boolean recTileOn = activity.isDiagRecording();
        layout.addView(M3Ui.categoryTile(
            activity,
            tr("Чёрный ящик (запись лога)", "Blackbox Diagnostic Log"),
            tr("logcat + IL2CPP + конвертер + скины", "logcat + IL2CPP + converter + skins"),
            recTileOn ? "REC" : "OFF",
            new View.OnClickListener() {
                @Override public void onClick(View v) { activity.toggleDiagRecording(); }
            }
        ));

        layout.addView(M3Ui.sectionHeader(activity, tr("Живые моды (без перезапуска)", "Live Mods (no restart needed)")));

        final int initFovProg = (modFov >= 50f) ? clampInt(Math.round(modFov) - 49, 1, 71) : 0;
        final M3Ui.SliderHolder fovH = M3Ui.sliderCard(
            activity,
            tr("FOV камеры: ", "Camera FOV: ") + (initFovProg == 0 ? tr("Стандарт", "Default") : (49 + initFovProg) + "\u00B0"),
            71, initFovProg, null
        );
        fovH.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int p, boolean u) {
                fovH.label.setText(tr("FOV камеры: ", "Camera FOV: ") + (p == 0 ? tr("Стандарт", "Default") : (49 + p) + "\u00B0"));
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) { }
        });
        layout.addView(fovH.card);

        final int initSpdProg = clampInt(Math.round((modSpeedMult - 1.0f) * 100f), 0, 150);
        final M3Ui.SliderHolder spdH = M3Ui.sliderCard(
            activity,
            String.format(Locale.US, tr("Скорость движения: %.2fx", "Move Speed: %.2fx"), 1.0f + initSpdProg / 100f),
            150, initSpdProg, null
        );
        spdH.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int p, boolean u) {
                spdH.label.setText(String.format(Locale.US, tr("Скорость движения: %.2fx", "Move Speed: %.2fx"), 1.0f + p / 100f));
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) { }
        });
        layout.addView(spdH.card);

        final int initJmpProg = clampInt(Math.round((modJumpMult - 1.0f) * 100f), 0, 100);
        final M3Ui.SliderHolder jmpH = M3Ui.sliderCard(
            activity,
            String.format(Locale.US, tr("Высота прыжка: %.2fx", "Jump Height: %.2fx"), 1.0f + initJmpProg / 100f),
            100, initJmpProg, null
        );
        jmpH.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int p, boolean u) {
                jmpH.label.setText(String.format(Locale.US, tr("Высота прыжка: %.2fx", "Jump Height: %.2fx"), 1.0f + p / 100f));
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) { }
        });
        layout.addView(jmpH.card);

        final M3Ui.SwitchRow boostBox = new M3Ui.SwitchRow(activity, tr("Бесконечный буст", "Infinite Boost"), null, modInfBoost);
        layout.addView(boostBox);

        final M3Ui.SwitchRow policeBox = new M3Ui.SwitchRow(activity, tr("Отключить полицию", "Disable Police"), "No Police", modNoPolice);
        layout.addView(policeBox);

        activeModDlg = new M3Ui.M3DialogBuilder(activity)
            .setTitle(tr("Моды (MOD)", "Mods (MOD)"))
            .setView(layout)
            .setPositiveButton(tr("Применить", "Apply"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    int fp = fovH.slider.getProgress();
                    modFov = (fp == 0) ? 0f : (49f + fp);
                    modSpeedMult = 1.0f + spdH.slider.getProgress() / 100f;
                    modJumpMult = 1.0f + jmpH.slider.getProgress() / 100f;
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
        if (activeModDlg != null) {
            activeModDlg.setOnDismissListener(new DialogInterface.OnDismissListener() {
                @Override public void onDismiss(DialogInterface d) { activeModDlg = null; }
            });
        }
    }

    private void showMusicModsDialog() {
        final List<File> tracks = activity.listCustomMusicFiles();
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);

        String curTitle = activity.getCurrentMusicTitle();
        if (curTitle != null && !curTitle.isEmpty()) {
            layout.addView(M3Ui.statusPill(activity, tr("Сейчас играет: ", "Now playing: ") + curTitle, true));
        }

        TextView info = M3Ui.captionText(activity, tr(
            "Нажмите на трек для запуска (.mp3 / .ogg / .wav). Музыка игры сама уступит место.",
            "Tap a track to play (.mp3 / .ogg / .wav). Game music pauses automatically."
        ));
        info.setPadding(M3Ui.dp(activity, 2), 0, M3Ui.dp(activity, 2), M3Ui.dp(activity, 10));
        layout.addView(info);

        LinearLayout navRow = new LinearLayout(activity);
        navRow.setOrientation(LinearLayout.HORIZONTAL);
        navRow.setLayoutParams(M3Ui.matchWrap(0, M3Ui.dp(activity, 8)));
        TextView prevBtn = M3Ui.pillButton(activity, tr("\u23EE Пред. трек", "\u23EE Prev Track"), M3Ui.BTN_TONAL, new View.OnClickListener() {
            @Override public void onClick(View v) { activity.prevMusicTrack(); }
        });
        LinearLayout.LayoutParams nlp1 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        nlp1.setMargins(0, 0, M3Ui.dp(activity, 8), 0);
        navRow.addView(prevBtn, nlp1);

        TextView nextBtn = M3Ui.pillButton(activity, tr("След. трек \u23ED", "Next Track \u23ED"), M3Ui.BTN_TONAL, new View.OnClickListener() {
            @Override public void onClick(View v) { activity.skipMusicTrack(); }
        });
        navRow.addView(nextBtn, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        layout.addView(navRow);

        if (!tracks.isEmpty()) {
            TextView playAllBtn = M3Ui.pillButton(activity, tr("\u25B6 Играть все свои (без музыки игры)", "\u25B6 Play All Custom (Custom Only)"), M3Ui.BTN_TONAL, new View.OnClickListener() {
                @Override public void onClick(View v) {
                    activity.playAllCustomMusic(tracks, true);
                    Toast.makeText(activity, tr("Загружен свой плейлист: ", "Custom playlist queued: ") + tracks.size(), Toast.LENGTH_SHORT).show();
                }
            });
            playAllBtn.setLayoutParams(M3Ui.matchWrap(0, M3Ui.dp(activity, 10)));
            layout.addView(playAllBtn);
        }

        final Dialog dlg = new M3Ui.M3DialogBuilder(activity)
            .setTitle(tr("Своя музыка (", "Custom Music (") + tracks.size() + ")")
            .setView(layout)
            .setPositiveButton(tr("Добавить трек", "Add Track"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) { activity.launchMusicImport(); }
            })
            .setNegativeButton(tr("Назад", "Back"), null)
            .create();

        for (final File f : tracks) {
            LinearLayout row = new LinearLayout(activity);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setLayoutParams(M3Ui.matchWrap(0, M3Ui.dp(activity, 8)));

            TextView playBtn = M3Ui.pillButton(activity, "\u25B6  " + f.getName(), M3Ui.BTN_TONAL, new View.OnClickListener() {
                @Override public void onClick(View v) {
                    activity.queueCustomMusicFile(f, true);
                    Toast.makeText(activity, tr("Трек отправлен в плеер", "Track queued to player"), Toast.LENGTH_SHORT).show();
                }
            });
            playBtn.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
            LinearLayout.LayoutParams plp = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
            plp.setMargins(0, 0, M3Ui.dp(activity, 8), 0);
            row.addView(playBtn, plp);

            TextView delBtn = M3Ui.pillButton(activity, "\u2715", M3Ui.BTN_DANGER, new View.OnClickListener() {
                @Override public void onClick(View v) {
                    f.delete();
                    dlg.dismiss();
                    showMusicModsDialog();
                }
            });
            row.addView(delBtn);
            layout.addView(row);
        }

        if (tracks.isEmpty()) {
            LinearLayout emptyCard = M3Ui.card(activity);
            emptyCard.addView(M3Ui.captionText(activity, tr("Список пуст. Нажмите «Добавить трек» ниже.", "List is empty. Tap \"Add Track\" below.")));
            layout.addView(emptyCard);
        }
        dlg.show();
    }

    private void showBundleModsDialog() {
        List<BrcTouchActivity.ModEntry> packs = activity.loadModRegistry();
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);

        LinearLayout infoCard = M3Ui.card(activity);
        infoCard.addView(M3Ui.captionText(
            activity,
            tr("Путь данных: ", "Data path: ") + activity.resolvePersistentRoot().getAbsolutePath() + "/Assets\n\n"
            + tr("Поддерживаются: Android AssetBundle замены (char_*, текстуры, шейдеры), .zip и ARM64 .so плагины.\nПК-моды (.cbb / .dll) без портирования под Android IL2CPP не работают.",
                 "Supported: Android AssetBundle replacements (char_*, textures, shaders), .zip and ARM64 .so plugins.\nPC .dll mods without Android IL2CPP porting are not supported.")
        ));
        layout.addView(infoCard);

        LinearLayout actRow = new LinearLayout(activity);
        actRow.setOrientation(LinearLayout.HORIZONTAL);
        actRow.setLayoutParams(M3Ui.matchWrap(0, M3Ui.dp(activity, 10)));
        TextView impBtn = M3Ui.pillButton(activity, tr("+ Импорт мода", "+ Import Mod"), M3Ui.BTN_PRIMARY, new View.OnClickListener() {
            @Override public void onClick(View v) { activity.launchModImport(); }
        });
        LinearLayout.LayoutParams ilp = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        ilp.setMargins(0, 0, M3Ui.dp(activity, 8), 0);
        actRow.addView(impBtn, ilp);

        TextView rstBtn = M3Ui.pillButton(activity, tr("Перезапустить", "Restart Game"), M3Ui.BTN_TONAL, new View.OnClickListener() {
            @Override public void onClick(View v) { activity.restartGame(); }
        });
        actRow.addView(rstBtn, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        layout.addView(actRow);

        final Dialog dlg = new M3Ui.M3DialogBuilder(activity)
            .setTitle(tr("Моды ассетов и .so (", "Asset Mods & .so (") + packs.size() + ")")
            .setView(layout)
            .setNegativeButton(tr("Назад", "Back"), null)
            .create();

        for (final BrcTouchActivity.ModEntry p : packs) {
            LinearLayout row = new LinearLayout(activity);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setLayoutParams(M3Ui.matchWrap(0, M3Ui.dp(activity, 8)));

            M3Ui.SwitchRow sw = new M3Ui.SwitchRow(activity, p.name, p.type + " \u2022 " + p.files.size() + " files", p.enabled);
            LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
            slp.setMargins(0, 0, M3Ui.dp(activity, 8), 0);
            sw.setLayoutParams(slp);
            sw.setOnCheckedChangeListener(new M3Ui.OnCheckedListener() {
                @Override public void onCheckedChanged(M3Ui.SwitchRow r, boolean checked) {
                    activity.setModEnabled(p.id, checked);
                    Toast.makeText(activity, tr("Перезапустите игру для применения ассетов", "Restart the game to apply assets"), Toast.LENGTH_SHORT).show();
                }
            });
            row.addView(sw);

            TextView delBtn = M3Ui.pillButton(activity, "\u2715", M3Ui.BTN_DANGER, new View.OnClickListener() {
                @Override public void onClick(View v) {
                    activity.deleteMod(p.id);
                    dlg.dismiss();
                    showBundleModsDialog();
                }
            });
            row.addView(delBtn);
            layout.addView(row);
        }

        if (packs.isEmpty()) {
            LinearLayout emptyCard = M3Ui.card(activity);
            emptyCard.addView(M3Ui.captionText(activity, tr("Моды ещё не установлены.", "No mods installed yet.")));
            layout.addView(emptyCard);
        }
        dlg.show();
    }

    private void showSavesDialog() {
        List<File> files = activity.listSaveFiles();
        File dir = activity.resolveSaveDataDir();

        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);

        layout.addView(M3Ui.statusPill(activity, tr("Папка: ", "Folder: ") + dir.getAbsolutePath(), false));

        if (files.isEmpty()) {
            LinearLayout emptyCard = M3Ui.card(activity);
            emptyCard.addView(M3Ui.captionText(activity, tr("Файлы сохранений не найдены.", "No save files found.")));
            layout.addView(emptyCard);
        } else {
            layout.addView(M3Ui.sectionHeader(activity, tr("Найдено файлов (", "Files found (") + files.size() + ")"));
            LinearLayout listCard = M3Ui.card(activity);
            for (int i = 0; i < files.size(); i++) {
                File f = files.get(i);
                LinearLayout row = new LinearLayout(activity);
                row.setOrientation(LinearLayout.HORIZONTAL);
                row.setGravity(Gravity.CENTER_VERTICAL);
                row.setPadding(0, M3Ui.dp(activity, 4), 0, M3Ui.dp(activity, 4));

                TextView nameTv = M3Ui.bodyText(activity, f.getName());
                nameTv.setTypeface(M3Ui.TF_MEDIUM);
                nameTv.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
                row.addView(nameTv);

                TextView szTv = M3Ui.captionText(activity, Math.max(1L, f.length() / 1024L) + tr(" КБ", " KB"));
                szTv.setBackground(M3Ui.roundBg(M3Ui.SURFACE_VARIANT, M3Ui.dpF(activity, 999f), 0, 0));
                szTv.setPadding(M3Ui.dp(activity, 8), M3Ui.dp(activity, 2), M3Ui.dp(activity, 8), M3Ui.dp(activity, 2));
                row.addView(szTv);
                listCard.addView(row);
            }
            layout.addView(listCard);
        }

        TextView note = M3Ui.captionText(activity, tr(
            "Поддерживается импорт: brc-saves-*.zip, rushfuture_save_*.zip (Dallas), 100% сейвы с ПК (.zip / .brp).",
            "Supported imports: brc-saves-*.zip, rushfuture_save_*.zip (Dallas), 100% PC saves (.zip / .brp)."
        ));
        note.setPadding(M3Ui.dp(activity, 2), 0, M3Ui.dp(activity, 2), 0);
        layout.addView(note);

        new M3Ui.M3DialogBuilder(activity)
            .setTitle(tr("Менеджер сейвов (SAV)", "Save Manager (SAV)"))
            .setView(layout)
            .setPositiveButton(tr("Экспорт ZIP", "Export ZIP"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    activity.launchSaveExport();
                }
            })
            .setNeutralButton(tr("Импорт", "Import"), new DialogInterface.OnClickListener() {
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

    private void showDisplayDialog() {
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);

        String activeGfx = activity.getGraphicsInfo();
        layout.addView(M3Ui.statusPill(
            activity,
            tr("Активный рендер: ", "Active Renderer: ") + (activeGfx.isEmpty() ? tr("загрузка...", "loading...") : activeGfx),
            true
        ));

        layout.addView(M3Ui.sectionHeader(activity, tr("Быстрый пресет оптимизации", "Quick Optimization Preset")));
        final M3Ui.SegmentedGroup presetGroup = new M3Ui.SegmentedGroup(activity, new String[] {
            tr("Макс. FPS", "Max FPS"),
            tr("Баланс", "Balanced"),
            tr("Макс. граф.", "Ultra")
        });
        layout.addView(presetGroup);

        layout.addView(M3Ui.sectionHeader(activity, tr("1. Экран и разрешение", "1. Display & Resolution")));
        LinearLayout card1 = M3Ui.card(activity);
        final M3Ui.PickerRow aspectPick = new M3Ui.PickerRow(activity, tr("Соотношение сторон (Aspect Ratio)", "Aspect Ratio"),
            aspectLabels(), clampInt(aspectIdx, 0, ASPECT_COUNT - 1));
        card1.addView(aspectPick);
        final M3Ui.PickerRow scalePick = new M3Ui.PickerRow(activity, tr("Разрешение рендера (буст FPS)", "Render Scale (FPS Boost)"),
            scaleLabels(), indexOfInt(SCALE_VALUES, renderScalePct));
        card1.addView(scalePick);
        final M3Ui.SwitchRow stretchBox = new M3Ui.SwitchRow(activity, tr("Растянуть на весь экран", "Stretch to Fullscreen"), "Stretch", stretchDisplay);
        card1.addView(stretchBox);
        final TextView previewTv = M3Ui.statusPill(activity, "", false);
        previewTv.setLayoutParams(M3Ui.matchWrap(M3Ui.dp(activity, 2), 0));
        card1.addView(previewTv);
        layout.addView(card1);

        layout.addView(M3Ui.sectionHeader(activity, tr("2. Движок и кадровый ритм", "2. Renderer & Frame Pacing")));
        LinearLayout card2 = M3Ui.card(activity);
        final String[] rendLabels = langEn
            ? new String[] { "Auto (Vulkan default)", "Force Vulkan", "Force OpenGL ES 3" }
            : new String[] { "Авто (Vulkan по умолч.)", "Принудительно Vulkan", "Принудительно OpenGL ES 3" };
        final M3Ui.PickerRow rendPick = new M3Ui.PickerRow(activity, tr("Графический API (нужен перезапуск)", "Graphics API (Requires Restart)"),
            rendLabels, clampInt(gfxRenderer, 0, 2));
        card2.addView(rendPick);

        final int[] fpsVals = { 0, 30, 45, 60, 90, 120, -1 };
        final String[] fpsLabels = langEn
            ? new String[] { "Game Default", "30 FPS (Battery)", "45 FPS", "60 FPS", "90 FPS", "120 FPS", "Uncapped (144+)" }
            : new String[] { "Как в игре", "30 FPS (Экономия)", "45 FPS", "60 FPS", "90 FPS", "120 FPS", "Без лимита (144+)" };
        final M3Ui.PickerRow fpsPick = new M3Ui.PickerRow(activity, tr("Лимит FPS (Target FPS)", "Target FPS Limit"),
            fpsLabels, indexOfInt(fpsVals, gfxTargetFps));
        card2.addView(fpsPick);

        final int[] vsyncVals = { -1, 0, 1, 2 };
        final String[] vsyncLabels = langEn
            ? new String[] { "Game Default", "Off (Low latency / Peak FPS)", "Every VBlank (1:1)", "Half Refresh (1:2)" }
            : new String[] { "Как в игре", "Выкл (Меньше лаг / Выше FPS)", "Вкл (1:1 без разрывов)", "Половина (1:2)" };
        final M3Ui.PickerRow vsyncPick = new M3Ui.PickerRow(activity, tr("Вертикальная синхронизация (VSync)", "VSync"),
            vsyncLabels, indexOfInt(vsyncVals, gfxVsync));
        card2.addView(vsyncPick);

        final int[] queuedVals = { -1, 1, 2, 3 };
        final String[] queuedLabels = langEn
            ? new String[] { "Game Default (2)", "1 Frame (Min Input Lag)", "2 Frames (Balanced)", "3 Frames (Smoother)" }
            : new String[] { "Как в игре (2)", "1 кадр (Мин. инпут-лаг)", "2 кадра (Баланс)", "3 кадра (Плавнее)" };
        final M3Ui.PickerRow queuedPick = new M3Ui.PickerRow(activity, tr("Очередь кадров GPU (maxQueuedFrames)", "GPU Frame Queue"),
            queuedLabels, indexOfInt(queuedVals, gfxMaxQueued));
        card2.addView(queuedPick);
        layout.addView(card2);

        layout.addView(M3Ui.sectionHeader(activity, tr("3. Графика и оптимизация GPU/CPU", "3. Graphics & Optimization")));
        LinearLayout card3 = M3Ui.card(activity);
        final int[] ppVals = { 0, 1, 2 };
        final String[] ppLabels = langEn
            ? new String[] { "Full (Game Default)", "No PP Antialiasing (+FPS)", "Off (Max FPS — No Bloom/AO)" }
            : new String[] { "Полная (Как в игре)", "Без PP-сглаживания (+FPS)", "Выкл. полностью (Макс. FPS)" };
        final M3Ui.PickerRow ppPick = new M3Ui.PickerRow(activity, tr("Пост-обработка (Post-Processing)", "Post-Processing"),
            ppLabels, indexOfInt(ppVals, gfxPostProcess));
        card3.addView(ppPick);

        final int[] msaaVals = { -1, 0, 2, 4 };
        final String[] msaaLabels = langEn
            ? new String[] { "Game Default", "Off (0x — +FPS & Cooler)", "2x MSAA", "4x MSAA" }
            : new String[] { "Как в игре", "Выкл (0x — +FPS и холоднее)", "2x MSAA", "4x MSAA" };
        final M3Ui.PickerRow msaaPick = new M3Ui.PickerRow(activity, tr("Сглаживание MSAA", "MSAA Anti-Aliasing"),
            msaaLabels, indexOfInt(msaaVals, gfxMsaa));
        card3.addView(msaaPick);

        final int[] shVals = { -1, 0, 1, 2 };
        final String[] shLabels = langEn
            ? new String[] { "Game Default", "Off (+Max FPS)", "Hard Shadows (Faster)", "Soft Shadows (All)" }
            : new String[] { "Как в игре", "Выкл (Макс. FPS)", "Жёсткие (Hard — быстрее)", "Мягкие (All)" };
        final M3Ui.PickerRow shPick = new M3Ui.PickerRow(activity, tr("Тени", "Shadows"),
            shLabels, indexOfInt(shVals, gfxShadows));
        card3.addView(shPick);

        final int[] shResVals = { -1, 0, 1, 2, 3 };
        final String[] shResLabels = langEn
            ? new String[] { "Game Default", "Low", "Medium", "High", "Very High (4K)" }
            : new String[] { "Как в игре", "Низкое", "Среднее", "Высокое", "Очень высокое (4K)" };
        final M3Ui.PickerRow shResPick = new M3Ui.PickerRow(activity, tr("Разрешение теней", "Shadow Resolution"),
            shResLabels, indexOfInt(shResVals, gfxShadowRes));
        card3.addView(shResPick);

        final int[] casVals = { -1, 1, 2, 4 };
        final String[] casLabels = langEn
            ? new String[] { "Game Default", "1 Cascade (Fastest)", "2 Cascades", "4 Cascades" }
            : new String[] { "Как в игре", "1 каскад (Быстрее)", "2 каскада", "4 каскада" };
        final M3Ui.PickerRow casPick = new M3Ui.PickerRow(activity, tr("Каскады теней", "Shadow Cascades"),
            casLabels, indexOfInt(casVals, gfxShadowCasc));
        card3.addView(casPick);

        final float[] shDistVals = { 0f, 12f, 20f, 30f, 50f };
        final String[] shDistLabels = langEn
            ? new String[] { "Game Default", "12 m (Fast)", "20 m", "30 m", "50 m (Far)" }
            : new String[] { "Как в игре", "12 м (Быстро)", "20 м", "30 м", "50 м (Далеко)" };
        final M3Ui.PickerRow shDistPick = new M3Ui.PickerRow(activity, tr("Дальность теней", "Shadow Distance"),
            shDistLabels, indexOfFloat(shDistVals, gfxShadowDist));
        card3.addView(shDistPick);

        final float[] lodVals = { 0f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f };
        final String[] lodLabels = langEn
            ? new String[] { "Game Default", "0.5x (Ultra FPS)", "0.75x (Optimized)", "1.0x (Standard)", "1.5x", "2.0x (Max Detail)" }
            : new String[] { "Как в игре", "0.5x (Ультра FPS)", "0.75x (Оптим.)", "1.0x (Стандарт)", "1.5x", "2.0x (Макс. детали)" };
        final M3Ui.PickerRow lodPick = new M3Ui.PickerRow(activity, tr("Дальность детализации (LOD Bias)", "LOD Detail Distance"),
            lodLabels, indexOfFloat(lodVals, gfxLodBias));
        card3.addView(lodPick);

        final float[] farVals = { 0f, 120f, 200f, 350f, 600f };
        final String[] farLabels = langEn
            ? new String[] { "Game Default", "120 m (City FPS)", "200 m (Balanced)", "350 m", "600 m" }
            : new String[] { "Как в игре", "120 м (+FPS в городе)", "200 м (Баланс)", "350 м", "600 м" };
        final M3Ui.PickerRow farPick = new M3Ui.PickerRow(activity, tr("Дальность камеры (Far Clip)", "Camera View Distance"),
            farLabels, indexOfFloat(farVals, gfxFarClip));
        card3.addView(farPick);

        final int[] anisoVals = { -1, 0, 1, 2 };
        final String[] anisoLabels = langEn
            ? new String[] { "Game Default", "Off (Faster)", "Per Texture", "Force Enable" }
            : new String[] { "Как в игре", "Выкл (Быстрее)", "По текстурам", "Принудительно" };
        final M3Ui.PickerRow anisoPick = new M3Ui.PickerRow(activity, tr("Анизотропная фильтрация", "Anisotropic Filtering"),
            anisoLabels, indexOfInt(anisoVals, gfxAniso));
        card3.addView(anisoPick);

        final M3Ui.SwitchRow dynBoneBox = new M3Ui.SwitchRow(
            activity,
            tr("Откл. физику одежды/волос", "Disable Cloth/Hair Physics"),
            "+CPU FPS",
            gfxDynBones != 0
        );
        card3.addView(dynBoneBox);
        layout.addView(card3);

        final Runnable updatePreview = new Runnable() {
            @Override public void run() {
                int a = aspectPick.getSelectedItemPosition();
                int s = SCALE_VALUES[scalePick.getSelectedItemPosition()];
                boolean st = stretchBox.isChecked();
                int[] dims = BrcTouchActivity.computeDisplayDims(viewW, viewH, a, s);
                String onScreen = (a == 0 || st) ? (viewW + "x" + viewH + tr(" (растянуто)", " (stretched)")) : (dims[0] + "x" + dims[1]);
                previewTv.setText(tr("Рендер: ", "Render: ") + dims[2] + "x" + dims[3] + tr(" | На экране: ", " | Screen: ") + onScreen);
            }
        };
        updatePreview.run();

        presetGroup.setOnSegmentListener(new M3Ui.OnSegmentListener() {
            @Override public void onSegmentSelected(int index) {
                if (index == 0) {
                    scalePick.setSelection(indexOfInt(SCALE_VALUES, 75));
                    vsyncPick.setSelection(1);
                    queuedPick.setSelection(1);
                    ppPick.setSelection(2);
                    msaaPick.setSelection(1);
                    shPick.setSelection(2);
                    shResPick.setSelection(1);
                    casPick.setSelection(1);
                    shDistPick.setSelection(1);
                    lodPick.setSelection(2);
                    farPick.setSelection(2);
                    anisoPick.setSelection(1);
                    dynBoneBox.setChecked(true);
                } else if (index == 1) {
                    scalePick.setSelection(indexOfInt(SCALE_VALUES, 85));
                    vsyncPick.setSelection(1);
                    queuedPick.setSelection(2);
                    ppPick.setSelection(1);
                    msaaPick.setSelection(1);
                    shPick.setSelection(3);
                    shResPick.setSelection(2);
                    casPick.setSelection(1);
                    shDistPick.setSelection(2);
                    lodPick.setSelection(3);
                    farPick.setSelection(3);
                    anisoPick.setSelection(2);
                    dynBoneBox.setChecked(false);
                } else {
                    scalePick.setSelection(0);
                    vsyncPick.setSelection(2);
                    queuedPick.setSelection(2);
                    ppPick.setSelection(0);
                    msaaPick.setSelection(3);
                    shPick.setSelection(3);
                    shResPick.setSelection(4);
                    casPick.setSelection(3);
                    shDistPick.setSelection(4);
                    lodPick.setSelection(5);
                    farPick.setSelection(4);
                    anisoPick.setSelection(3);
                    dynBoneBox.setChecked(false);
                }
                updatePreview.run();
            }
        });

        M3Ui.OnPickerSelectListener itemListener = new M3Ui.OnPickerSelectListener() {
            @Override public void onSelected(M3Ui.PickerRow p, int pos) { updatePreview.run(); }
        };
        aspectPick.setOnSelectedListener(itemListener);
        scalePick.setOnSelectedListener(itemListener);
        stretchBox.setOnCheckedChangeListener(new M3Ui.OnCheckedListener() {
            @Override public void onCheckedChanged(M3Ui.SwitchRow b, boolean checked) { updatePreview.run(); }
        });

        final int prevRenderer = gfxRenderer;
        new M3Ui.M3DialogBuilder(activity)
            .setTitle(tr("Экран и графика", "Display & Graphics"))
            .setView(layout)
            .setPositiveButton(tr("Применить", "Apply"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    aspectIdx = aspectPick.getSelectedItemPosition();
                    renderScalePct = SCALE_VALUES[scalePick.getSelectedItemPosition()];
                    stretchDisplay = stretchBox.isChecked();
                    gfxRenderer = rendPick.getSelectedItemPosition();
                    gfxTargetFps = fpsVals[fpsPick.getSelectedItemPosition()];
                    gfxVsync = vsyncVals[vsyncPick.getSelectedItemPosition()];
                    gfxMaxQueued = queuedVals[queuedPick.getSelectedItemPosition()];
                    gfxPostProcess = ppVals[ppPick.getSelectedItemPosition()];
                    gfxMsaa = msaaVals[msaaPick.getSelectedItemPosition()];
                    gfxShadows = shVals[shPick.getSelectedItemPosition()];
                    gfxShadowRes = shResVals[shResPick.getSelectedItemPosition()];
                    gfxShadowCasc = casVals[casPick.getSelectedItemPosition()];
                    gfxShadowDist = shDistVals[shDistPick.getSelectedItemPosition()];
                    gfxLodBias = lodVals[lodPick.getSelectedItemPosition()];
                    gfxFarClip = farVals[farPick.getSelectedItemPosition()];
                    gfxAniso = anisoVals[anisoPick.getSelectedItemPosition()];
                    gfxDynBones = dynBoneBox.isChecked() ? 1 : 0;
                    activity.applyDisplayMode(viewW, viewH, aspectIdx, renderScalePct, stretchDisplay);
                    pushGraphicsConfig();
                    saveLayout();
                    invalidate();
                    if (gfxRenderer != prevRenderer) {
                        new M3Ui.M3DialogBuilder(activity)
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
                        new M3Ui.M3DialogBuilder(activity)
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
        new M3Ui.M3DialogBuilder(activity)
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

    private void showBtnOptionsDialog() {
        final float oS = btnGlobalScale;
        final int oA = uiAlphaPct, oV = vibeStrength, oSHP = stickHitPct;
        final boolean oH = showKeyHints, oG = autoHideGamepad, oSE = stickExpandHit;
        btnOptPreview = true;
        invalidate();

        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);

        final int initS = clampInt(Math.round(oS * 100f) - 50, 0, 130);
        final M3Ui.SliderHolder hS = M3Ui.sliderCard(activity, tr("Размер кнопок: ", "Button Size: ") + (50 + initS) + "%", 130, initS, null);
        hS.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int pr, boolean u) {
                btnGlobalScale = (50 + pr) / 100f;
                applyBtnStyle();
                hS.label.setText(tr("Размер кнопок: ", "Button Size: ") + (50 + pr) + "%");
                invalidate();
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) { }
        });
        layout.addView(hS.card);

        final int initA = clampInt(oA - 15, 0, 85);
        final M3Ui.SliderHolder hA = M3Ui.sliderCard(activity, tr("Прозрачность: ", "Opacity: ") + (15 + initA) + "%", 85, initA, null);
        hA.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int pr, boolean u) {
                uiAlphaPct = 15 + pr;
                applyBtnStyle();
                hA.label.setText(tr("Прозрачность: ", "Opacity: ") + (15 + pr) + "%");
                invalidate();
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) { }
        });
        layout.addView(hA.card);

        final M3Ui.SliderHolder hV = M3Ui.sliderCard(activity, tr("Вибрация: ", "Vibration: ") + (oV == 0 ? tr("Выкл", "Off") : oV + "%"), 100, oV, null);
        hV.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int pr, boolean u) {
                hV.label.setText(tr("Вибрация: ", "Vibration: ") + (pr == 0 ? tr("Выкл", "Off") : pr + "%"));
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) {
                vibrateBtn(sb.getProgress());
            }
        });
        layout.addView(hV.card);

        final M3Ui.SwitchRow cbH = new M3Ui.SwitchRow(activity, tr("Подсказки клавиш", "Key Badges"), tr("Мини-кружок на кнопке", "Mini circle badge"), oH);
        cbH.setOnCheckedChangeListener(new M3Ui.OnCheckedListener() {
            @Override public void onCheckedChanged(M3Ui.SwitchRow b, boolean c) { showKeyHints = c; invalidate(); }
        });
        layout.addView(cbH);

        final M3Ui.SwitchRow cbG = new M3Ui.SwitchRow(activity, tr("Авто-скрытие при геймпаде", "Auto-hide on Gamepad"), null, oG);
        layout.addView(cbG);

        final int initSHP = clampInt(oSHP - 120, 0, 140);
        final M3Ui.SliderHolder hSH = M3Ui.sliderCard(activity, tr("Радиус захвата стика: ", "Stick Hit Radius: ") + (120 + initSHP) + "%", 140, initSHP, null);
        hSH.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int pr, boolean u) {
                stickHitPct = 120 + pr;
                hSH.label.setText(tr("Радиус захвата стика: ", "Stick Hit Radius: ") + stickHitPct + "%");
                invalidate();
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) { }
        });
        hSH.card.setVisibility(oSE ? View.VISIBLE : View.GONE);

        final M3Ui.SwitchRow cbSE = new M3Ui.SwitchRow(
            activity,
            tr("Увеличенная зона стика", "Expanded Stick Hit Zone"),
            tr("Невидимый радиус захвата вокруг стика", "Invisible grab radius around stick"),
            oSE
        );
        cbSE.setOnCheckedChangeListener(new M3Ui.OnCheckedListener() {
            @Override public void onCheckedChanged(M3Ui.SwitchRow b, boolean c) {
                stickExpandHit = c;
                hSH.card.setVisibility(c ? View.VISIBLE : View.GONE);
                invalidate();
            }
        });
        layout.addView(cbSE);
        layout.addView(hSH.card);

        final Runnable rst = new Runnable() {
            @Override public void run() {
                btnGlobalScale = oS; uiAlphaPct = oA; vibeStrength = oV; showKeyHints = oH; autoHideGamepad = oG;
                stickExpandHit = oSE; stickHitPct = oSHP;
                btnOptPreview = false; applyBtnStyle(); invalidate();
            }
        };

        new M3Ui.M3DialogBuilder(activity)
            .setTitle(tr("Кнопки и вибрация", "Buttons & Haptics"))
            .setView(layout)
            .setPositiveButton(tr("Сохранить", "Save"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    btnGlobalScale = (50 + hS.slider.getProgress()) / 100f;
                    uiAlphaPct = 15 + hA.slider.getProgress();
                    vibeStrength = hV.slider.getProgress();
                    showKeyHints = cbH.isChecked();
                    autoHideGamepad = cbG.isChecked();
                    stickExpandHit = cbSE.isChecked();
                    stickHitPct = 120 + hSH.slider.getProgress();
                    if (!autoHideGamepad) gamepadAutoHidden = false;
                    btnOptPreview = false;
                    applyBtnStyle();
                    syncVirtualMode();
                    saveLayout();
                    invalidate();
                }
            })
            .setNeutralButton(tr("Сброс", "Reset"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    btnGlobalScale = 1.18f; uiAlphaPct = 100; vibeStrength = 45;
                    stickExpandHit = true; stickHitPct = 185;
                    btnOptPreview = false; showKeyHints = true; autoHideGamepad = true;
                    applyBtnStyle(); saveLayout(); invalidate();
                }
            })
            .setNegativeButton(tr("Отмена", "Cancel"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) { rst.run(); }
            })
            .setOnCancelListener(new DialogInterface.OnCancelListener() {
                @Override public void onCancel(DialogInterface d) { rst.run(); }
            })
            .show();
    }

    private void showCamSensDialog() {
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);

        final int initProg = Math.max(0, Math.min(370, Math.round(camSens * 100f) - 30));
        final M3Ui.SliderHolder sensH = M3Ui.sliderCard(
            activity,
            tr("Скорость камеры: ", "Camera Sensitivity: ") + (30 + initProg) + "%",
            370, initProg, null
        );
        sensH.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int p, boolean fromUser) {
                sensH.label.setText(tr("Скорость камеры: ", "Camera Sensitivity: ") + (30 + p) + "%");
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) { }
        });
        layout.addView(sensH.card);

        final int initBoost = Math.max(0, Math.min(150, Math.round(camBoost * 100f) - 100));
        final M3Ui.SliderHolder boostH = M3Ui.sliderCard(
            activity,
            tr("Ускорение резких свайпов: ", "Fast Swipe Boost: ") + (100 + initBoost) + "%",
            150, initBoost, null
        );
        boostH.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int p, boolean fromUser) {
                boostH.label.setText(tr("Ускорение резких свайпов: ", "Fast Swipe Boost: ") + (100 + p) + "%");
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) { }
        });
        layout.addView(boostH.card);

        final int initZone = clampInt(camZoneLeftPct, 0, 75);
        final M3Ui.SliderHolder zoneH = M3Ui.sliderCard(
            activity,
            initZone == 0 ? tr("Левая граница тач-камеры: весь экран (0%)", "Touch Camera Left Edge: Full screen (0%)")
                          : tr("Левая граница тач-камеры: от ", "Touch Camera Left Edge: from ") + initZone + "%",
            75, initZone, null
        );
        zoneH.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int p, boolean fromUser) {
                zoneH.label.setText(p == 0
                    ? tr("Левая граница тач-камеры: весь экран (0%)", "Touch Camera Left Edge: Full screen (0%)")
                    : tr("Левая граница тач-камеры: от ", "Touch Camera Left Edge: from ") + p + "%");
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) { }
        });
        layout.addView(zoneH.card);

        final M3Ui.SwitchRow invBox = new M3Ui.SwitchRow(activity, tr("Инверсия Y камеры", "Invert Camera Y"), null, camInvertY);
        layout.addView(invBox);

        final M3Ui.SwitchRow stickCamBox = new M3Ui.SwitchRow(
            activity,
            tr("Камера через стик x35", "Stick Camera x35"),
            tr("Эксперим. вместо мыши", "Experimental instead of mouse"),
            hybridUseStick
        );
        layout.addView(stickCamBox);

        int diag = activity.getMouseHookDiag();
        layout.addView(M3Ui.statusPill(activity, tr("Хук камеры: 0x", "Camera Hook: 0x") + Integer.toHexString(diag), diag != 0));

        new M3Ui.M3DialogBuilder(activity)
            .setTitle(tr("Настройка камеры", "Camera Settings"))
            .setView(layout)
            .setPositiveButton(tr("Сохранить", "Save"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    camSens = (30 + sensH.slider.getProgress()) / 100f;
                    camBoost = (100 + boostH.slider.getProgress()) / 100f;
                    camZoneLeftPct = clampInt(zoneH.slider.getProgress(), 0, 75);
                    camInvertY = invBox.isChecked();
                    hybridUseStick = stickCamBox.isChecked();
                    setAnalogCamera(0f, 0f);
                    saveLayout();
                    invalidate();
                }
            })
            .setNegativeButton(tr("Отмена", "Cancel"), null)
            .show();
    }

    private void showAddDialog() {
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);

        final String[] keyLabels = new String[KEY_OPTIONS.length];
        for (int i = 0; i < KEY_OPTIONS.length; i++) keyLabels[i] = KEY_OPTIONS[i].toString();

        final M3Ui.PickerRow keyPick = new M3Ui.PickerRow(activity, tr("Клавиша / действие", "Key / Action"), keyLabels, 0);
        layout.addView(keyPick);

        final M3Ui.TextFieldBox labelField = new M3Ui.TextFieldBox(activity, tr("Подпись на кнопке", "Button Label"), KEY_OPTIONS[0].defaultLabel);
        layout.addView(labelField);

        keyPick.setOnSelectedListener(new M3Ui.OnPickerSelectListener() {
            @Override public void onSelected(M3Ui.PickerRow p, int pos) {
                labelField.editText.setText(KEY_OPTIONS[pos].defaultLabel);
            }
        });

        final M3Ui.SliderHolder sizeH = M3Ui.sliderCard(activity, tr("Размер: 100%", "Size: 100%"), 150, 50, null);
        sizeH.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int p, boolean fromUser) {
                sizeH.label.setText(tr("Размер: ", "Size: ") + (50 + p) + "%");
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) { }
        });
        layout.addView(sizeH.card);

        new M3Ui.M3DialogBuilder(activity)
            .setTitle(tr("Добавить кнопку", "Add Button"))
            .setView(layout)
            .setPositiveButton(tr("Добавить", "Add"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    KeyOption opt = KEY_OPTIONS[keyPick.getSelectedItemPosition()];
                    String lbl = labelField.editText.getText().toString().trim();
                    if (lbl.isEmpty()) lbl = opt.defaultLabel;
                    float sc = (50 + sizeH.slider.getProgress()) / 100f;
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

        final String[] keyLabels = new String[KEY_OPTIONS.length];
        int currentIdx = 0;
        for (int i = 0; i < KEY_OPTIONS.length; i++) {
            keyLabels[i] = KEY_OPTIONS[i].toString();
            if (KEY_OPTIONS[i].keyCode == b.keyCode && KEY_OPTIONS[i].mouseBtn == b.mouseBtn && KEY_OPTIONS[i].vAction == b.vAction) {
                currentIdx = i;
            }
        }

        final M3Ui.PickerRow keyPick = new M3Ui.PickerRow(activity, tr("Клавиша / действие", "Key / Action"), keyLabels, currentIdx);
        layout.addView(keyPick);

        final M3Ui.TextFieldBox labelField = new M3Ui.TextFieldBox(activity, tr("Подпись на кнопке", "Button Label"), b.label);
        layout.addView(labelField);

        final int initProg = Math.max(0, Math.min(150, Math.round(b.scale * 100f) - 50));
        final M3Ui.SliderHolder sizeH = M3Ui.sliderCard(activity, tr("Размер: ", "Size: ") + (50 + initProg) + "%", 150, initProg, null);
        sizeH.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int p, boolean fromUser) {
                sizeH.label.setText(tr("Размер: ", "Size: ") + (50 + p) + "%");
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) { }
        });
        layout.addView(sizeH.card);

        new M3Ui.M3DialogBuilder(activity)
            .setTitle(tr("Настройка кнопки: ", "Edit Button: ") + b.label)
            .setView(layout)
            .setPositiveButton(tr("Сохранить", "Save"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    KeyOption opt = KEY_OPTIONS[keyPick.getSelectedItemPosition()];
                    b.keyCode = opt.keyCode;
                    b.mouseBtn = opt.mouseBtn;
                    b.vAction = opt.vAction;
                    String lbl = labelField.editText.getText().toString().trim();
                    if (!lbl.isEmpty()) b.label = lbl;
                    b.scale = (50 + sizeH.slider.getProgress()) / 100f;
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

        final int initProg = Math.max(0, Math.min(150, Math.round(stickScale * 100f) - 50));
        final M3Ui.SliderHolder sizeH = M3Ui.sliderCard(activity, tr("Размер стика: ", "Stick Size: ") + (50 + initProg) + "%", 150, initProg, null);
        sizeH.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int p, boolean fromUser) {
                sizeH.label.setText(tr("Размер стика: ", "Stick Size: ") + (50 + p) + "%");
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) { }
        });
        layout.addView(sizeH.card);

        final int initHitP = clampInt(stickHitPct - 120, 0, 140);
        final M3Ui.SliderHolder hitH = M3Ui.sliderCard(activity, tr("Радиус захвата: ", "Capture Radius: ") + (120 + initHitP) + "%", 140, initHitP, null);
        hitH.slider.setOnSliderChangeListener(new M3Ui.OnSliderChangeListener() {
            @Override public void onProgressChanged(M3Ui.SliderView sb, int p, boolean fromUser) {
                hitH.label.setText(tr("Радиус захвата: ", "Capture Radius: ") + (120 + p) + "%");
            }
            @Override public void onStopTrackingTouch(M3Ui.SliderView sb) { }
        });
        hitH.card.setVisibility(stickExpandHit ? View.VISIBLE : View.GONE);

        final M3Ui.SwitchRow expandBox = new M3Ui.SwitchRow(
            activity,
            tr("Увеличенная зона нажатия", "Expanded Hit Zone"),
            tr("Невидимый радиус, чтобы проще попадать пальцем", "Invisible extra radius for easier thumb grab"),
            stickExpandHit
        );
        expandBox.setOnCheckedChangeListener(new M3Ui.OnCheckedListener() {
            @Override public void onCheckedChanged(M3Ui.SwitchRow b, boolean c) {
                hitH.card.setVisibility(c ? View.VISIBLE : View.GONE);
            }
        });
        layout.addView(expandBox);
        layout.addView(hitH.card);

        new M3Ui.M3DialogBuilder(activity)
            .setTitle(tr("Настройка стика", "Stick Settings"))
            .setView(layout)
            .setPositiveButton(tr("Сохранить", "Save"), new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    stickScale = (50 + sizeH.slider.getProgress()) / 100f;
                    stickExpandHit = expandBox.isChecked();
                    stickHitPct = 120 + hitH.slider.getProgress();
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
        new M3Ui.M3DialogBuilder(activity)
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
