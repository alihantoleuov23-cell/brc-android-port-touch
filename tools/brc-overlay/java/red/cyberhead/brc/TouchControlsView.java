package red.cyberhead.brc;

import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.system.Os;
import android.system.OsConstants;
import java.io.BufferedReader;
import java.io.FileReader;
import android.os.Handler;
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
    private static final int MODE_BUILTIN = 3;  // Built-in BRC Android v1.1.0 touch overlay

    private static final String[] ASPECT_LABELS = new String[] {
        "Полный экран (Нативный)",
        "16:9 (Широкоэкранный)",
        "16:10 (Wide)",
        "4:3 (Классика / Место для кнопок)",
        "5:4 (Квадратнее)",
        "21:9 (Ультраширокий)"
    };
    private static final int[] SCALE_VALUES = new int[] { 100, 85, 75, 60, 50 };
    private static final String[] SCALE_LABELS = new String[] {
        "100% — Нативное качество",
        "85% — Лёгкий буст FPS",
        "75% — Рекомендуется (Баланс FPS)",
        "60% — Высокий FPS",
        "50% — Максимум FPS (Низкое)"
    };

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

        Btn(String label, float nx, float ny, float scale, int keyCode, int mouseBtn, int vAction) {
            this.label = label;
            this.nx = nx;
            this.ny = ny;
            this.scale = scale;
            this.keyCode = keyCode;
            this.mouseBtn = mouseBtn;
            this.vAction = vAction;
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

    private final RectF padToggleRect = new RectF();
    private final RectF editToggleRect = new RectF();
    private final RectF addBtnRect = new RectF();
    private final RectF modeBtnRect = new RectF();
    private final RectF resBtnRect = new RectF();
    private final RectF fpsBtnRect = new RectF();
    private final RectF camBtnRect = new RectF();
    private final RectF savBtnRect = new RectF();
    private final RectF modBtnRect = new RectF();
    private final RectF resetBtnRect = new RectF();
    private final RectF hudRect = new RectF();

    private final List<Btn> buttons = new ArrayList<>();
    private boolean controlsVisible = true;
    private boolean editMode = false;

    private int viewW = 1, viewH = 1;
    private float unit = 100f;

    private int inputMode = MODE_HYBRID;
    private boolean showHud = true;
    private boolean camInvertY = false;
    private boolean hybridUseStick = false;

    private int aspectIdx = 0;      // 0=Native, 1=16:9, 2=16:10, 3=4:3, 4=5:4, 5=21:9
    private int renderScalePct = 100;
    private boolean stretchDisplay = false;

    private float modFov = 0f;
    private float modSpeedMult = 1.0f;
    private float modJumpMult = 1.0f;
    private boolean modInfBoost = false;
    private boolean modNoPolice = false;
    private boolean modConfigPushed = false;

    private boolean stickEnabled = true;
    private float stickNx = 0.12f, stickNy = 0.77f, stickScale = 1.0f;
    private float knobX, knobY;
    private int stickPid = -1;
    private boolean wHeld, aHeld, sHeld, dHeld;

    private int camPid = -1;
    private float camLastX, camLastY;
    private float camSens = 1.15f;
    private float camBoost = 1.00f;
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
    private int frameCounter = 0;
    private long fpsWindowStartNs = 0L;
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
            if (showHud) {
                if (fpsWindowStartNs == 0L) fpsWindowStartNs = frameTimeNanos;
                frameCounter++;
                long dtNs = frameTimeNanos - fpsWindowStartNs;
                if (dtNs >= 500_000_000L) {
                    currentFps = (frameCounter * 1_000_000_000f) / dtNs;
                    frameCounter = 0;
                    fpsWindowStartNs = frameTimeNanos;
                    if (!editMode) invalidate();
                }
            }
            Choreographer.getInstance().postFrameCallback(this);
        }
    };

    private final Runnable hudTickRunnable = new Runnable() {
        @Override public void run() {
            syncVirtualMode();
            if (showHud && !editMode) {
                invalidate();
            }
            uiHandler.postDelayed(this, 1000);
        }
    };

    public TouchControlsView(BrcTouchActivity activity) {
        super(activity);
        this.activity = activity;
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
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        uiHandler.removeCallbacks(hudTickRunnable);
        uiHandler.postDelayed(hudTickRunnable, 1000);
        updateFpsLoop();
    }

    @Override
    protected void onDetachedFromWindow() {
        fpsLoopActive = false;
        stopRamSampler();
        try { Choreographer.getInstance().removeFrameCallback(frameCallback); } catch (Throwable ignored) { }
        uiHandler.removeCallbacks(hudTickRunnable);
        uiHandler.removeCallbacks(camStopRunnable);
        super.onDetachedFromWindow();
    }

    private void updateFpsLoop() {
        boolean want = isAttachedToWindow() && (showHud || controlsVisible);
        if (want && !fpsLoopActive) {
            fpsLoopActive = true;
            frameCounter = 0;
            fpsWindowStartNs = 0L;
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
        editStrokePaint.setStrokeWidth(Math.max(3f, unit * 0.04f));
        knobRingPaint.setStrokeWidth(Math.max(2f, unit * 0.025f));
        textPaint.setTextSize(unit * 0.24f);
        hudTextPaint.setTextSize(unit * 0.23f);
        hudFpsPaint.setTextSize(unit * 0.23f);

        float bw = unit * 0.82f, mw = unit * 0.96f, bh = unit * 0.46f, gap = unit * 0.06f, top = unit * 0.14f;
        float cx = w * 0.5f;
        padToggleRect.set(cx - bw - gap * 0.5f, top, cx - gap * 0.5f, top + bh);
        editToggleRect.set(cx + gap * 0.5f, top, cx + bw + gap * 0.5f, top + bh);

        resBtnRect.set(padToggleRect.left - bw - gap, top, padToggleRect.left - gap, top + bh);
        modeBtnRect.set(resBtnRect.left - mw - gap, top, resBtnRect.left - gap, top + bh);
        addBtnRect.set(modeBtnRect.left - bw - gap, top, modeBtnRect.left - gap, top + bh);
        savBtnRect.set(addBtnRect.left - bw - gap, top, addBtnRect.left - gap, top + bh);

        fpsBtnRect.set(editToggleRect.right + gap, top, editToggleRect.right + bw + gap, top + bh);
        camBtnRect.set(fpsBtnRect.right + gap, top, fpsBtnRect.right + bw + gap, top + bh);
        modBtnRect.set(camBtnRect.right + gap, top, camBtnRect.right + bw + gap, top + bh);
        resetBtnRect.set(modBtnRect.right + gap, top, modBtnRect.right + bw + gap, top + bh);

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
        stickNx = 0.12f;
        stickNy = 0.77f;
        stickScale = 1.0f;
        camSens = 1.15f;

        buttons.add(new Btn("\u25B2", 0.12f, 0.36f, 0.85f, KeyEvent.KEYCODE_DPAD_UP, 0, BrcTouchActivity.BTN_PHONE_UP));
        buttons.add(new Btn("\u25BC", 0.12f, 0.54f, 0.85f, KeyEvent.KEYCODE_DPAD_DOWN, 0, BrcTouchActivity.BTN_PHONE_DOWN));
        buttons.add(new Btn("\u25C0", 0.065f, 0.45f, 0.85f, KeyEvent.KEYCODE_DPAD_LEFT, 0, BrcTouchActivity.BTN_PHONE_LEFT));
        buttons.add(new Btn("\u25B6", 0.175f, 0.45f, 0.85f, KeyEvent.KEYCODE_DPAD_RIGHT, 0, BrcTouchActivity.BTN_PHONE_RIGHT));

        buttons.add(new Btn("ESC", 0.065f, 0.11f, 0.90f, KeyEvent.KEYCODE_ESCAPE, 0, BrcTouchActivity.BTN_PAUSE));
        buttons.add(new Btn("OK", 0.135f, 0.11f, 0.90f, KeyEvent.KEYCODE_ENTER, 0, BrcTouchActivity.BTN_MENU_CONFIRM));

        buttons.add(new Btn("JMP", 0.90f, 0.80f, 1.35f, KeyEvent.KEYCODE_SPACE, 0, BrcTouchActivity.BTN_JUMP));
        buttons.add(new Btn("BST", 0.80f, 0.83f, 1.05f, KeyEvent.KEYCODE_SHIFT_LEFT, 0, BrcTouchActivity.BTN_BOOST));
        buttons.add(new Btn("SLD", 0.81f, 0.65f, 1.05f, KeyEvent.KEYCODE_CTRL_LEFT, 0, BrcTouchActivity.BTN_SLIDE));
        buttons.add(new Btn("SPR", 0.91f, 0.60f, 1.05f, KeyEvent.KEYCODE_E, 0, BrcTouchActivity.BTN_SPRAY));
        buttons.add(new Btn("BRD", 0.72f, 0.74f, 0.95f, KeyEvent.KEYCODE_Q, 0, BrcTouchActivity.BTN_STYLE));
        buttons.add(new Btn("DNC", 0.72f, 0.56f, 0.95f, KeyEvent.KEYCODE_F, 0, BrcTouchActivity.BTN_DANCE));
        buttons.add(new Btn("T1", 0.82f, 0.47f, 0.95f, KeyEvent.KEYCODE_J, 0, BrcTouchActivity.BTN_TRICK1));
        buttons.add(new Btn("T2", 0.91f, 0.42f, 0.95f, KeyEvent.KEYCODE_K, 0, BrcTouchActivity.BTN_TRICK2));
        buttons.add(new Btn("T3", 0.73f, 0.38f, 0.95f, KeyEvent.KEYCODE_L, 0, BrcTouchActivity.BTN_TRICK3));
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
            root.put("showHud", showHud);
            root.put("camInvertY", camInvertY);
            root.put("hybridUseStick", hybridUseStick);
            root.put("aspectIdx", aspectIdx);
            root.put("renderScalePct", renderScalePct);
            root.put("stretchDisplay", stretchDisplay);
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
            sp.edit().putString(KEY_LAYOUT, root.toString()).apply();
        } catch (Exception ignored) { }
    }

    private boolean loadLayout() {
        try {
            SharedPreferences sp = activity.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
            String json = sp.getString(KEY_LAYOUT, null);
            if (json == null || json.isEmpty()) return false;
            JSONObject root = new JSONObject(json);
            stickEnabled = root.optBoolean("stickEnabled", true);
            stickNx = (float) root.optDouble("stickNx", 0.12);
            stickNy = (float) root.optDouble("stickNy", 0.77);
            stickScale = (float) root.optDouble("stickScale", 1.0);
            int layoutVer = root.optInt("layoutVer", 1);
            camSens = (float) root.optDouble("camSens", 1.15);
            camBoost = (float) root.optDouble("camBoost", 1.00);
            if (layoutVer < 2) {
                camSens = clamp(camSens * (9.5f / 34.0f), 0.70f, 1.80f);
                camBoost = 1.00f;
            }
            inputMode = clampInt(root.optInt("inputMode", MODE_HYBRID), MODE_HYBRID, MODE_BUILTIN);
            showHud = root.optBoolean("showHud", true);
            camInvertY = root.optBoolean("camInvertY", false);
            hybridUseStick = root.optBoolean("hybridUseStick", false);
            aspectIdx = clampInt(root.optInt("aspectIdx", 0), 0, ASPECT_LABELS.length - 1);
            renderScalePct = clampInt(root.optInt("renderScalePct", 100), 25, 100);
            stretchDisplay = root.optBoolean("stretchDisplay", false);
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
        if (inputMode == MODE_BUILTIN) return "M:1.1";
        return "M:PC";
    }

    private boolean wantsVirtualController() {
        return controlsVisible && !editMode && (inputMode == MODE_HYBRID || inputMode == MODE_GAMEPAD);
    }

    private void syncVirtualMode() {
        boolean ready = activity.isBridgeReady();
        if (ready && !modConfigPushed) {
            activity.applyModConfig(modFov, modInfBoost, modSpeedMult, modJumpMult, modNoPolice);
            activity.autoLoadStartupPlugins();
            activity.syncBoundSkinsToNative();
            modConfigPushed = true;
        }
        if (ready) {
            activity.setUseBuiltInTouch(inputMode == MODE_BUILTIN);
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
        boolean wantMouse = controlsVisible && !editMode
            && (inputMode == MODE_PC || (inputMode == MODE_HYBRID && !hybridUseStick))
            && ready;
        if (wantMouse != mouseHookState) {
            activity.resetCameraDelta();
            activity.setMouseHookEnabled(wantMouse);
            mouseHookState = wantMouse;
        }
    }

    private void flushCameraFrame() {
        if (!controlsVisible || editMode) {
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

        Paint topStroke = editMode ? editStrokePaint : strokePaint;
        canvas.drawRoundRect(padToggleRect, 18f, 18f, controlsVisible ? bgPaint : activePaint);
        canvas.drawRoundRect(padToggleRect, 18f, 18f, topStroke);
        drawCenteredText(canvas, controlsVisible ? "PAD" : "PAD OFF", padToggleRect.centerX(), padToggleRect.centerY());

        if (controlsVisible || editMode) {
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

            boolean customRes = (aspectIdx != 0 || renderScalePct < 100 || stretchDisplay);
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
        }

        if (showHud && !editMode) {
            drawHud(canvas);
        }

        if ((!controlsVisible || inputMode == MODE_BUILTIN) && !editMode) return;

        Paint st = editMode ? editStrokePaint : strokePaint;
        Paint fill = editMode ? editPaint : bgPaint;

        if (stickEnabled) {
            float scx = stickCx(), scy = stickCy(), sr = stickR(), kr = knobR();
            canvas.drawCircle(scx, scy, sr, fill);
            canvas.drawCircle(scx, scy, sr, st);
            float kx = editMode ? scx : knobX;
            float ky = editMode ? scy : knobY;
            canvas.drawCircle(kx, ky, kr, stickPid != -1 ? activePaint : knobPaint);
            canvas.drawCircle(kx, ky, kr, knobRingPaint);
        }

        for (Btn b : buttons) {
            float cx = b.cx(viewW), cy = b.cy(viewH), r = b.r(unit);
            boolean down = b.pid != -1 || b == editDraggingBtn;
            canvas.drawCircle(cx, cy, r, down ? activePaint : fill);
            canvas.drawCircle(cx, cy, r, st);
            drawCenteredText(canvas, b.label, cx, cy);
        }
    }

    private void drawHud(Canvas canvas) {
        String fpsStr;
        if (currentFps >= 0f) {
            int f = Math.round(currentFps);
            float ms = currentFps > 0.5f ? (1000f / currentFps) : 99.9f;
            fpsStr = String.format(Locale.US, "%d FPS %.1fms", f, ms);
            if (f >= 50) hudFpsPaint.setColor(0xFF55FF88);
            else if (f >= 30) hudFpsPaint.setColor(0xFFFFCC33);
            else hudFpsPaint.setColor(0xFFFF5555);
        } else {
            fpsStr = "-- FPS";
            hudFpsPaint.setColor(0xFFCCCCCC);
        }

        String ramStr;
        if (appRamMb >= 1024) {
            ramStr = String.format(Locale.US, " | RAM %.2fG (%.1f/%.0fG)", appRamMb / 1024f, freeRamGb, totalRamGb);
        } else {
            ramStr = String.format(Locale.US, " | RAM %dM (%.1f/%.0fG)", appRamMb, freeRamGb, totalRamGb);
        }

        float w1 = hudFpsPaint.measureText(fpsStr);
        float w2 = hudTextPaint.measureText(ramStr);
        float padX = unit * 0.16f;
        float boxW = w1 + w2 + padX * 2f;
        float boxH = unit * 0.42f;
        float right = viewW - unit * 0.18f;
        float top = unit * 0.14f;
        hudRect.set(right - boxW, top, right, top + boxH);
        canvas.drawRoundRect(hudRect, 14f, 14f, hudBgPaint);
        canvas.drawRoundRect(hudRect, 14f, 14f, strokePaint);

        Paint.FontMetrics fm = hudTextPaint.getFontMetrics();
        float baseline = hudRect.centerY() - (fm.ascent + fm.descent) * 0.5f;
        canvas.drawText(fpsStr, hudRect.left + padX, baseline, hudFpsPaint);
        canvas.drawText(ramStr, hudRect.left + padX + w1, baseline, hudTextPaint);
    }

    private void drawCenteredText(Canvas c, String s, float cx, float cy) {
        Paint.FontMetrics fm = textPaint.getFontMetrics();
        c.drawText(s, cx, cy - (fm.ascent + fm.descent) * 0.5f, textPaint);
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        int action = e.getActionMasked();
        int idx = e.getActionIndex();
        int pid = e.getPointerId(idx);

        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            float x = e.getX(idx);
            float y = e.getY(idx);

            if (padToggleRect.contains(x, y)) {
                if (action == MotionEvent.ACTION_DOWN) {
                    controlsVisible = !controlsVisible;
                    if (!controlsVisible) { editMode = false; releaseAll(); }
                    syncVirtualMode();
                    updateFpsLoop();
                    invalidate();
                }
                return true;
            }

            if ((controlsVisible || editMode) && editToggleRect.contains(x, y)) {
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
                        showHud = !showHud;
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
                if (action == MotionEvent.ACTION_DOWN) {
                    for (int i = buttons.size() - 1; i >= 0; i--) {
                        Btn b = buttons.get(i);
                        if (dist(x, y, b.cx(viewW), b.cy(viewH)) <= Math.max(b.r(unit) * 1.15f, unit * 0.45f)) {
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

            if (!controlsVisible || inputMode == MODE_BUILTIN) return false;

            if (stickEnabled && stickPid == -1 && dist(x, y, stickCx(), stickCy()) <= stickR() * 1.35f) {
                stickPid = pid;
                syncVirtualMode();
                updateStick(x, y);
                invalidate();
                return true;
            }

            for (Btn b : buttons) {
                if (b.pid == -1 && dist(x, y, b.cx(viewW), b.cy(viewH)) <= b.r(unit) * 1.18f) {
                    b.pid = pid;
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

            if (!controlsVisible) return false;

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
            return handled || controlsVisible;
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
            "Не менять",
            "0: Vinyl (girl1)", "1: Frank", "2: Coil (ringdude)", "3: Red (metalHead)",
            "4: Tryce (blockGuy)", "5: Bel (spaceGirl)", "6: Rave / Rietveld (angel)", "7: Mesh (eightBall)",
            "8: Dummy", "9: DJ Cyber (dj)", "10: Eclipse (medusa)", "11: Dot Exe (boarder)",
            "12: Faux (headMan)", "13: Flesh Prince (prince)", "14: Jetpack Boss", "15: Felix (legendFace)",
            "16: Oldhead", "17: Base (robot)", "18: Jay (skate)", "19: Solace (wideKid)",
            "20: Futurism", "21: Rise (pufferGirl)", "22: Shine (bunGirl)", "23: Faux No-Jetpack",
            "24: EightBall Boss", "25: Red Felix (Legend)"
        };
        final String[] outfitNames = new String[] {
            "Костюм 1 (Стандарт)", "Костюм 2", "Костюм 3", "Костюм 4"
        };
        final String[] styleNames = new String[] {
            "Не менять стиль", "0: Пешком", "1: BMX", "2: Скейтборд", "3: Ролики", "4: Спец-скейт"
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
        tSk.setText("CrewBoom 3D скины (.cbb / .zip):");
        tSk.setTextColor(0xFF9CDCFE);
        layout.addView(tSk);

        LinearLayout topBtns = new LinearLayout(activity);
        topBtns.setOrientation(LinearLayout.HORIZONTAL);
        Button impSkinBtn = new Button(activity);
        impSkinBtn.setText("+ Импорт (.cbb/.zip)");
        impSkinBtn.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        impSkinBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { activity.launchSkinImport(); }
        });
        topBtns.addView(impSkinBtn);

        Button rstSkinBtn = new Button(activity);
        rstSkinBtn.setText("Сброс скина");
        rstSkinBtn.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        rstSkinBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { activity.clearCustomSkin(); }
        });
        topBtns.addView(rstSkinBtn);
        layout.addView(topBtns);

        final List<BrcTouchActivity.SkinItem> skins = activity.listSkinItems();
        if (skins.isEmpty()) {
            TextView emptyTv = new TextView(activity);
            emptyTv.setText("Нет импортированных CrewBoom-скинов. Нажмите «+ Импорт (.cbb/.zip)».");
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
                bLbl.setText("Заменяет персонажа в игре (авто-свап при переключении):");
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
                actBtn.setText("Активировать: " + si.label);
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
                        Toast.makeText(activity, "Удалён: " + si.label, Toast.LENGTH_SHORT).show();
                    }
                });
                rowBtns.addView(delBtn);
                card.addView(rowBtns);
                layout.addView(card);
            }
        }

        TextView tChar = new TextView(activity);
        tChar.setText("\nБыстрая смена персонажа / стиля вручную:");
        tChar.setTextColor(0xFFFFFFFF);
        layout.addView(tChar);
        final Spinner charSpin = new Spinner(activity);
        charSpin.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_spinner_dropdown_item, charNames));
        layout.addView(charSpin);

        TextView tOut = new TextView(activity);
        tOut.setText("Костюм:");
        tOut.setTextColor(0xFFFFFFFF);
        layout.addView(tOut);
        final Spinner outfitSpin = new Spinner(activity);
        outfitSpin.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_spinner_dropdown_item, outfitNames));
        layout.addView(outfitSpin);

        TextView tSty = new TextView(activity);
        tSty.setText("Стиль передвижения:");
        tSty.setTextColor(0xFFFFFFFF);
        layout.addView(tSty);
        final Spinner styleSpin = new Spinner(activity);
        styleSpin.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_spinner_dropdown_item, styleNames));
        layout.addView(styleSpin);

        Button applyCharBtn = new Button(activity);
        applyCharBtn.setText("Применить персонажа / стиль");
        applyCharBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) {
                int cId = charSpin.getSelectedItemPosition() - 1;
                int oId = outfitSpin.getSelectedItemPosition();
                int sId = styleSpin.getSelectedItemPosition() - 1;
                activity.setPlayerLook(cId, oId, sId);
            }
        });
        layout.addView(applyCharBtn);

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Персонажи и CrewBoom Скины")
            .setView(sv)
            .setNegativeButton("Закрыть", null)
            .show();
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
        musicBtn.setText("Своя музыка (.mp3 / .ogg / .wav) [" + mCount + "]");
        musicBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { showMusicModsDialog(); }
        });
        layout.addView(musicBtn);

        Button bundlesBtn = new Button(activity);
        int pCount = activity.loadModRegistry().size();
        bundlesBtn.setText("Моды ассетов и плагины (.zip / Bundle / .so) [" + pCount + "]");
        bundlesBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { showBundleModsDialog(); }
        });
        layout.addView(bundlesBtn);

        Button skinsBtn = new Button(activity);
        int sCount = activity.listSkinItems().size();
        skinsBtn.setText("Персонажи, стили и скины (.cbb / 3D / PNG) [" + sCount + "]");
        skinsBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { showCharacterSkinDialog(); }
        });
        layout.addView(skinsBtn);

        TextView hdr = new TextView(activity);
        hdr.setText("\nЖивые моды (без перезапуска):");
        hdr.setTextColor(0xFF9CDCFE);
        layout.addView(hdr);

        final int initFovProg = (modFov >= 50f) ? clampInt(Math.round(modFov) - 49, 1, 71) : 0;
        final TextView fovTv = new TextView(activity);
        fovTv.setText("FOV камеры: " + (initFovProg == 0 ? "Стандарт" : (49 + initFovProg) + "\u00B0"));
        fovTv.setTextColor(0xFFFFFFFF);
        layout.addView(fovTv);

        final SeekBar fovSeek = new SeekBar(activity);
        fovSeek.setMax(71);
        fovSeek.setProgress(initFovProg);
        fovSeek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean u) {
                fovTv.setText("FOV камеры: " + (p == 0 ? "Стандарт" : (49 + p) + "\u00B0"));
            }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(fovSeek);

        final int initSpdProg = clampInt(Math.round((modSpeedMult - 1.0f) * 100f), 0, 150);
        final TextView spdTv = new TextView(activity);
        spdTv.setText(String.format(Locale.US, "Скорость движения: %.2fx", 1.0f + initSpdProg / 100f));
        spdTv.setTextColor(0xFFFFFFFF);
        layout.addView(spdTv);

        final SeekBar spdSeek = new SeekBar(activity);
        spdSeek.setMax(150);
        spdSeek.setProgress(initSpdProg);
        spdSeek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean u) {
                spdTv.setText(String.format(Locale.US, "Скорость движения: %.2fx", 1.0f + p / 100f));
            }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(spdSeek);

        final int initJmpProg = clampInt(Math.round((modJumpMult - 1.0f) * 100f), 0, 100);
        final TextView jmpTv = new TextView(activity);
        jmpTv.setText(String.format(Locale.US, "Высота прыжка: %.2fx", 1.0f + initJmpProg / 100f));
        jmpTv.setTextColor(0xFFFFFFFF);
        layout.addView(jmpTv);

        final SeekBar jmpSeek = new SeekBar(activity);
        jmpSeek.setMax(100);
        jmpSeek.setProgress(initJmpProg);
        jmpSeek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean u) {
                jmpTv.setText(String.format(Locale.US, "Высота прыжка: %.2fx", 1.0f + p / 100f));
            }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(jmpSeek);

        final CheckBox boostBox = new CheckBox(activity);
        boostBox.setText("Бесконечный буст");
        boostBox.setTextColor(0xFFFFFFFF);
        boostBox.setChecked(modInfBoost);
        layout.addView(boostBox);

        final CheckBox policeBox = new CheckBox(activity);
        policeBox.setText("Отключить полицию (No Police)");
        policeBox.setTextColor(0xFFFFFFFF);
        policeBox.setChecked(modNoPolice);
        layout.addView(policeBox);

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Моды (MOD)")
            .setView(sv)
            .setPositiveButton("Применить", new DialogInterface.OnClickListener() {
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
            .setNeutralButton("Сбросить всё", new DialogInterface.OnClickListener() {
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
            .setNegativeButton("Закрыть", null)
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

        TextView info = new TextView(activity);
        info.setText("Нажмите на трек, чтобы включить его в игре (.mp3 / .ogg / .wav).\n");
        info.setTextColor(0xFFD0D7DE);
        layout.addView(info);

        Button nextBtn = new Button(activity);
        nextBtn.setText("Следующий трек в плеере");
        nextBtn.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { activity.skipMusicTrack(); }
        });
        layout.addView(nextBtn);

        final AlertDialog dlg = new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Своя музыка (" + tracks.size() + ")")
            .setView(sv)
            .setPositiveButton("Добавить трек", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) { activity.launchMusicImport(); }
            })
            .setNegativeButton("Назад", null)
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
                    Toast.makeText(activity, "Трек отправлен в плеер", Toast.LENGTH_SHORT).show();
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
            empty.setText("\nСписок пуст. Нажмите «Добавить трек» ниже.");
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
        info.setText("Путь данных: " + activity.resolvePersistentRoot().getAbsolutePath()
            + "/Assets\n\nПоддерживаются: Android AssetBundle замены (char_*, текстуры, шейдеры), .zip и ARM64 .so плагины.\n"
            + "ПК-моды (.cbb / .dll) без портирования под Android IL2CPP не работают.\n");
        info.setTextColor(0xFFD0D7DE);
        layout.addView(info);

        final AlertDialog dlg = new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Моды ассетов и .so (" + packs.size() + ")")
            .setView(sv)
            .setPositiveButton("Импорт (.zip / Bundle / .so)", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) { activity.launchModImport(); }
            })
            .setNeutralButton("Перезапустить игру", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) { activity.restartGame(); }
            })
            .setNegativeButton("Назад", null)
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
                    Toast.makeText(activity, "Перезапустите игру для применения ассетов", Toast.LENGTH_SHORT).show();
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
            empty.setText("Моды ещё не установлены.");
            empty.setTextColor(0xFF9CDCFE);
            layout.addView(empty);
        }
        dlg.show();
    }

    private void showSavesDialog() {
        List<File> files = activity.listSaveFiles();
        File dir = activity.resolveSaveDataDir();
        StringBuilder sb = new StringBuilder();
        sb.append("Папка: ").append(dir.getAbsolutePath()).append("\n\n");
        if (files.isEmpty()) {
            sb.append("Файлы сохранений не найдены.");
        } else {
            sb.append("Найдено файлов (").append(files.size()).append("):\n");
            for (File f : files) {
                sb.append("• ").append(f.getName())
                  .append(" (").append(Math.max(1L, f.length() / 1024L)).append(" КБ)\n");
            }
        }
        sb.append("\nПоддерживается импорт: brc-saves-*.zip, rushfuture_save_*.zip (Dallas), 100% сейвы с ПК (.zip / .brp).");

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Менеджер сейвов (SAV)")
            .setMessage(sb.toString())
            .setPositiveButton("Экспорт в ZIP", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    activity.launchSaveExport();
                }
            })
            .setNeutralButton("Импорт (ZIP / BRP)", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    activity.launchSaveImport();
                }
            })
            .setNegativeButton("Закрыть", null)
            .show();
    }

    private void showDisplayDialog() {
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (unit * 0.28f);
        layout.setPadding(pad, pad, pad, pad);

        TextView t1 = new TextView(activity);
        t1.setText("Формат экрана (соотношение сторон):");
        t1.setTextColor(0xFFFFFFFF);
        layout.addView(t1);

        final Spinner aspectSpinner = new Spinner(activity);
        aspectSpinner.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_spinner_dropdown_item, ASPECT_LABELS));
        aspectSpinner.setSelection(clampInt(aspectIdx, 0, ASPECT_LABELS.length - 1));
        layout.addView(aspectSpinner);

        TextView t2 = new TextView(activity);
        t2.setText("Разрешение рендера (для FPS):");
        t2.setTextColor(0xFFFFFFFF);
        layout.addView(t2);

        final Spinner scaleSpinner = new Spinner(activity);
        scaleSpinner.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_spinner_dropdown_item, SCALE_LABELS));
        int scaleSel = 0;
        for (int i = 0; i < SCALE_VALUES.length; i++) {
            if (SCALE_VALUES[i] == renderScalePct) { scaleSel = i; break; }
        }
        scaleSpinner.setSelection(scaleSel);
        layout.addView(scaleSpinner);

        final CheckBox stretchBox = new CheckBox(activity);
        stretchBox.setText("Растянуть на весь экран (Stretch)");
        stretchBox.setTextColor(0xFFFFFFFF);
        stretchBox.setChecked(stretchDisplay);
        layout.addView(stretchBox);

        final TextView previewTv = new TextView(activity);
        previewTv.setTextColor(0xFF9CDCFE);
        layout.addView(previewTv);

        final Runnable updatePreview = new Runnable() {
            @Override public void run() {
                int a = aspectSpinner.getSelectedItemPosition();
                int s = SCALE_VALUES[scaleSpinner.getSelectedItemPosition()];
                boolean st = stretchBox.isChecked();
                int[] dims = BrcTouchActivity.computeDisplayDims(viewW, viewH, a, s);
                String onScreen = (a == 0 || st) ? (viewW + "x" + viewH + " (растянуто)") : (dims[0] + "x" + dims[1]);
                previewTv.setText("Рендер: " + dims[2] + "x" + dims[3] + " | На экране: " + onScreen);
            }
        };
        updatePreview.run();

        AdapterView.OnItemSelectedListener itemListener = new AdapterView.OnItemSelectedListener() {
            @Override public void onItemSelected(AdapterView<?> p, View v, int pos, long id) { updatePreview.run(); }
            @Override public void onNothingSelected(AdapterView<?> p) { }
        };
        aspectSpinner.setOnItemSelectedListener(itemListener);
        scaleSpinner.setOnItemSelectedListener(itemListener);
        stretchBox.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            @Override public void onCheckedChanged(CompoundButton b, boolean checked) { updatePreview.run(); }
        });

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Экран и разрешение")
            .setView(layout)
            .setPositiveButton("Применить", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    aspectIdx = aspectSpinner.getSelectedItemPosition();
                    renderScalePct = SCALE_VALUES[scaleSpinner.getSelectedItemPosition()];
                    stretchDisplay = stretchBox.isChecked();
                    activity.applyDisplayMode(viewW, viewH, aspectIdx, renderScalePct, stretchDisplay);
                    saveLayout();
                    invalidate();
                }
            })
            .setNeutralButton("Сброс (Натив)", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    aspectIdx = 0;
                    renderScalePct = 100;
                    stretchDisplay = false;
                    activity.applyDisplayMode(viewW, viewH, 0, 100, false);
                    saveLayout();
                    invalidate();
                }
            })
            .setNegativeButton("Отмена", null)
            .show();
    }

    private void showModeDialog() {
        final String[] labels = new String[] {
            "Гибрид: 360\u00B0 стик + Touch-камера (Рекомендуется)",
            "Геймпад: 360\u00B0 стик + Плавный R-стик",
            "ПК: клавиши WASD + мышь",
            "Встроенный тач v1.1.0 (скрыть наш оверлей)"
        };
        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Режим управления (Touch)")
            .setSingleChoiceItems(labels, inputMode, new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int which) {
                    inputMode = which;
                    releaseAll();
                    syncVirtualMode();
                    saveLayout();
                    invalidate();
                    d.dismiss();
                }
            })
            .setNegativeButton("Закрыть", null)
            .show();
    }

    private void showCamSensDialog() {
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (unit * 0.28f);
        layout.setPadding(pad, pad, pad, pad);

        final int initProg = Math.max(0, Math.min(370, Math.round(camSens * 100f) - 30));
        final TextView tv = new TextView(activity);
        tv.setText("Скорость камеры: " + (30 + initProg) + "%");
        tv.setTextColor(0xFFFFFFFF);
        layout.addView(tv);

        final SeekBar seek = new SeekBar(activity);
        seek.setMax(370);
        seek.setProgress(initProg);
        seek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean fromUser) { tv.setText("Скорость камеры: " + (30 + p) + "%"); }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(seek);

        final int initBoost = Math.max(0, Math.min(150, Math.round(camBoost * 100f) - 100));
        final TextView btv = new TextView(activity);
        btv.setText("Ускорение резких свайпов: " + (100 + initBoost) + "%");
        btv.setTextColor(0xFFFFFFFF);
        layout.addView(btv);

        final SeekBar bseek = new SeekBar(activity);
        bseek.setMax(150);
        bseek.setProgress(initBoost);
        bseek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean fromUser) { btv.setText("Ускорение резких свайпов: " + (100 + p) + "%"); }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(bseek);

        final CheckBox invBox = new CheckBox(activity);
        invBox.setText("Инверсия Y камеры");
        invBox.setTextColor(0xFFFFFFFF);
        invBox.setChecked(camInvertY);
        layout.addView(invBox);

        final CheckBox stickCamBox = new CheckBox(activity);
        stickCamBox.setText("Камера через стик x35 (эксперим. вместо мыши)");
        stickCamBox.setTextColor(0xFFD0D7DE);
        stickCamBox.setChecked(hybridUseStick);
        layout.addView(stickCamBox);

        final TextView diagTv = new TextView(activity);
        int diag = activity.getMouseHookDiag();
        diagTv.setText("Хук камеры: 0x" + Integer.toHexString(diag));
        diagTv.setTextColor(0xFF9CDCFE);
        layout.addView(diagTv);

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Настройка камеры")
            .setView(layout)
            .setPositiveButton("Сохранить", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    camSens = (30 + seek.getProgress()) / 100f;
                    camBoost = (100 + bseek.getProgress()) / 100f;
                    camInvertY = invBox.isChecked();
                    hybridUseStick = stickCamBox.isChecked();
                    setAnalogCamera(0f, 0f);
                    saveLayout();
                }
            })
            .setNegativeButton("Отмена", null)
            .show();
    }

    private void showAddDialog() {
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (unit * 0.28f);
        layout.setPadding(pad, pad, pad, pad);

        TextView t1 = new TextView(activity);
        t1.setText("Клавиша / действие:");
        layout.addView(t1);

        final Spinner spinner = new Spinner(activity);
        spinner.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_spinner_dropdown_item, KEY_OPTIONS));
        layout.addView(spinner);

        TextView t2 = new TextView(activity);
        t2.setText("Подпись на кнопке:");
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
        sizeText.setText("Размер: 100%");
        layout.addView(sizeText);

        final SeekBar sizeSeek = new SeekBar(activity);
        sizeSeek.setMax(150);
        sizeSeek.setProgress(50);
        sizeSeek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean fromUser) { sizeText.setText("Размер: " + (50 + p) + "%"); }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(sizeSeek);

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Добавить кнопку")
            .setView(layout)
            .setPositiveButton("Добавить", new DialogInterface.OnClickListener() {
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
            .setNegativeButton("Отмена", null)
            .show();
    }

    private void showEditButtonDialog(final Btn b) {
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (unit * 0.28f);
        layout.setPadding(pad, pad, pad, pad);

        TextView t1 = new TextView(activity);
        t1.setText("Клавиша / действие:");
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
        t2.setText("Подпись на кнопке:");
        layout.addView(t2);

        final EditText labelInput = new EditText(activity);
        labelInput.setInputType(InputType.TYPE_CLASS_TEXT);
        labelInput.setText(b.label);
        layout.addView(labelInput);

        final int initProg = Math.max(0, Math.min(150, Math.round(b.scale * 100f) - 50));
        final TextView sizeText = new TextView(activity);
        sizeText.setText("Размер: " + (50 + initProg) + "%");
        layout.addView(sizeText);

        final SeekBar sizeSeek = new SeekBar(activity);
        sizeSeek.setMax(150);
        sizeSeek.setProgress(initProg);
        sizeSeek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean fromUser) { sizeText.setText("Размер: " + (50 + p) + "%"); }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(sizeSeek);

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Настройка кнопки: " + b.label)
            .setView(layout)
            .setPositiveButton("Сохранить", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    KeyOption opt = (KeyOption) spinner.getSelectedItem();
                    b.keyCode = opt.keyCode;
                    b.mouseBtn = opt.mouseBtn;
                    b.vAction = opt.vAction;
                    String lbl = labelInput.getText().toString().trim();
                    if (!lbl.isEmpty()) b.label = lbl;
                    b.scale = (50 + sizeSeek.getProgress()) / 100f;
                    saveLayout();
                    invalidate();
                }
            })
            .setNeutralButton("Удалить", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    buttons.remove(b);
                    saveLayout();
                    invalidate();
                }
            })
            .setNegativeButton("Отмена", null)
            .show();
    }

    private void showEditStickDialog() {
        LinearLayout layout = new LinearLayout(activity);
        layout.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (unit * 0.28f);
        layout.setPadding(pad, pad, pad, pad);

        final int initProg = Math.max(0, Math.min(150, Math.round(stickScale * 100f) - 50));
        final TextView sizeText = new TextView(activity);
        sizeText.setText("Размер стика: " + (50 + initProg) + "%");
        layout.addView(sizeText);

        final SeekBar sizeSeek = new SeekBar(activity);
        sizeSeek.setMax(150);
        sizeSeek.setProgress(initProg);
        sizeSeek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar sb, int p, boolean fromUser) { sizeText.setText("Размер стика: " + (50 + p) + "%"); }
            @Override public void onStartTrackingTouch(SeekBar sb) { }
            @Override public void onStopTrackingTouch(SeekBar sb) { }
        });
        layout.addView(sizeSeek);

        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Настройка стика")
            .setView(layout)
            .setPositiveButton("Сохранить", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    stickScale = (50 + sizeSeek.getProgress()) / 100f;
                    saveLayout();
                    invalidate();
                }
            })
            .setNeutralButton("Скрыть стик", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    stickEnabled = false;
                    saveLayout();
                    invalidate();
                }
            })
            .setNegativeButton("Отмена", null)
            .show();
    }

    private void showResetDialog() {
        new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
            .setTitle("Сбросить раскладку?")
            .setMessage("Вернуть стандартное расположение кнопок и стика?")
            .setPositiveButton("Сбросить", new DialogInterface.OnClickListener() {
                @Override public void onClick(DialogInterface d, int w) {
                    loadDefaultLayout();
                    knobX = stickCx();
                    knobY = stickCy();
                    saveLayout();
                    invalidate();
                }
            })
            .setNegativeButton("Отмена", null)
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
