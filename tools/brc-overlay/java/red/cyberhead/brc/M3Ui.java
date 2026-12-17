package red.cyberhead.brc;

import android.animation.ValueAnimator;
import android.app.Dialog;
import android.content.Context;
import android.content.DialogInterface;
import android.content.res.ColorStateList;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.os.Build;
import android.text.InputType;
import android.text.TextUtils;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.view.animation.DecelerateInterpolator;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

public final class M3Ui {
    private M3Ui() { }

    public static final int SURFACE = 0xFF141318;
    public static final int SURFACE_CONTAINER = 0xFF1D1B22;
    public static final int SURFACE_CONTAINER_HIGH = 0xFF22202A;
    public static final int SURFACE_CONTAINER_HIGHEST = 0xFF2D2B37;
    public static final int SURFACE_VARIANT = 0xFF393646;
    public static final int ON_SURFACE = 0xFFF3EFF8;
    public static final int ON_SURFACE_VARIANT = 0xFFC5BFCF;
    public static final int OUTLINE = 0xFF4C4759;
    public static final int OUTLINE_SUBTLE = 0x29FFFFFF;
    public static final int ERROR_CONTAINER = 0xFF54262B;
    public static final int ON_ERROR_CONTAINER = 0xFFFFB4AB;
    public static final int SUCCESS = 0xFF8BE2A6;
    public static final int SUCCESS_CONTAINER = 0xFF1E372A;

    public static final int BTN_PRIMARY = 0;
    public static final int BTN_TONAL = 1;
    public static final int BTN_DANGER = 2;
    public static final int BTN_OUTLINED = 3;

    public static final Typeface TF_REGULAR = Typeface.create("sans-serif", Typeface.NORMAL);
    public static final Typeface TF_MEDIUM = Typeface.create("sans-serif-medium", Typeface.NORMAL);
    public static final Typeface TF_BOLD = Typeface.create("sans-serif-medium", Typeface.BOLD);

    public static int dp(Context ctx, float dp) {
        return Math.round(dpF(ctx, dp));
    }

    public static float dpF(Context ctx, float dp) {
        return TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, dp, ctx.getResources().getDisplayMetrics());
    }

    public static int primaryColor(Context ctx) {
        if (Build.VERSION.SDK_INT >= 31) {
            try {
                int id = ctx.getResources().getIdentifier("system_accent1_200", "color", "android");
                if (id != 0) {
                    int c = ctx.getColor(id);
                    int r = Color.red(c), g = Color.green(c), b = Color.blue(c);
                    double lum = 0.299 * r + 0.587 * g + 0.114 * b;
                    if (lum >= 135.0) return 0xFF000000 | (c & 0x00FFFFFF);
                }
            } catch (Throwable ignored) { }
        }
        return 0xFFC9C4FF;
    }

    public static int onPrimaryColor(Context ctx) {
        int p = primaryColor(ctx);
        int r = Math.max(0, Math.round(Color.red(p) * 0.22f));
        int g = Math.max(0, Math.round(Color.green(p) * 0.20f));
        int b = Math.max(0, Math.round(Color.blue(p) * 0.34f));
        return Color.rgb(r, g, b);
    }

    public static int primaryContainerColor(Context ctx) {
        int p = primaryColor(ctx);
        int r = Math.round(Color.red(p) * 0.28f + 0x24 * 0.72f);
        int g = Math.round(Color.green(p) * 0.28f + 0x22 * 0.72f);
        int b = Math.round(Color.blue(p) * 0.32f + 0x30 * 0.68f);
        return Color.rgb(Math.min(255, r), Math.min(255, g), Math.min(255, b));
    }

    public static int onPrimaryContainerColor(Context ctx) {
        int p = primaryColor(ctx);
        int r = Math.min(255, Math.round(Color.red(p) * 0.45f + 255 * 0.55f));
        int g = Math.min(255, Math.round(Color.green(p) * 0.45f + 255 * 0.55f));
        int b = Math.min(255, Math.round(Color.blue(p) * 0.45f + 255 * 0.55f));
        return Color.rgb(r, g, b);
    }

    public static int activeTrackColor(Context ctx) {
        int p = primaryColor(ctx);
        int r = Math.round(Color.red(p) * 0.68f + 0x38 * 0.32f);
        int g = Math.round(Color.green(p) * 0.68f + 0x34 * 0.32f);
        int b = Math.round(Color.blue(p) * 0.74f + 0x6E * 0.26f);
        return Color.rgb(Math.min(255, r), Math.min(255, g), Math.min(255, b));
    }

    public static GradientDrawable roundBg(int fill, float radiusPx, int strokePx, int strokeColor) {
        GradientDrawable gd = new GradientDrawable();
        gd.setShape(GradientDrawable.RECTANGLE);
        gd.setColor(fill);
        gd.setCornerRadius(radiusPx);
        if (strokePx > 0) gd.setStroke(strokePx, strokeColor);
        return gd;
    }

    public static GradientDrawable radiiBg(int fill, float[] radii8, int strokePx, int strokeColor) {
        GradientDrawable gd = new GradientDrawable();
        gd.setShape(GradientDrawable.RECTANGLE);
        gd.setColor(fill);
        gd.setCornerRadii(radii8);
        if (strokePx > 0) gd.setStroke(strokePx, strokeColor);
        return gd;
    }

    public static Drawable rippleBg(int fill, float radiusPx, int strokePx, int strokeColor, int rippleColor) {
        GradientDrawable bg = roundBg(fill, radiusPx, strokePx, strokeColor);
        GradientDrawable mask = roundBg(0xFFFFFFFF, radiusPx, 0, 0);
        return new RippleDrawable(ColorStateList.valueOf(rippleColor), bg, mask);
    }

    public static Drawable rippleRadiiBg(int fill, float[] radii8, int strokePx, int strokeColor, int rippleColor) {
        GradientDrawable bg = radiiBg(fill, radii8, strokePx, strokeColor);
        GradientDrawable mask = radiiBg(0xFFFFFFFF, radii8, 0, 0);
        return new RippleDrawable(ColorStateList.valueOf(rippleColor), bg, mask);
    }

    public static LinearLayout.LayoutParams matchWrap(int topMarginPx, int bottomMarginPx) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.setMargins(0, topMarginPx, 0, bottomMarginPx);
        return lp;
    }

    public static TextView titleText(Context ctx, String text) {
        TextView tv = new TextView(ctx);
        tv.setText(text);
        tv.setTypeface(TF_BOLD);
        tv.setTextColor(ON_SURFACE);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 20f);
        return tv;
    }

    public static TextView sectionHeader(Context ctx, String text) {
        TextView tv = new TextView(ctx);
        tv.setText(text);
        tv.setTypeface(TF_BOLD);
        tv.setTextColor(primaryColor(ctx));
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f);
        tv.setPadding(dp(ctx, 4), dp(ctx, 10), dp(ctx, 4), dp(ctx, 6));
        return tv;
    }

    public static TextView bodyText(Context ctx, String text) {
        TextView tv = new TextView(ctx);
        tv.setText(text);
        tv.setTypeface(TF_REGULAR);
        tv.setTextColor(ON_SURFACE);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f);
        tv.setLineSpacing(dpF(ctx, 2f), 1.0f);
        return tv;
    }

    public static TextView captionText(Context ctx, String text) {
        TextView tv = new TextView(ctx);
        tv.setText(text);
        tv.setTypeface(TF_REGULAR);
        tv.setTextColor(ON_SURFACE_VARIANT);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
        tv.setLineSpacing(dpF(ctx, 1.5f), 1.0f);
        return tv;
    }

    public static TextView statusPill(Context ctx, String text, boolean ok) {
        TextView tv = new TextView(ctx);
        tv.setText(text);
        tv.setTypeface(TF_MEDIUM);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
        tv.setTextColor(ok ? SUCCESS : onPrimaryContainerColor(ctx));
        tv.setBackground(roundBg(
            ok ? SUCCESS_CONTAINER : primaryContainerColor(ctx),
            dpF(ctx, 999f),
            dp(ctx, 1),
            ok ? 0x448BE2A6 : 0x33FFFFFF
        ));
        tv.setPadding(dp(ctx, 12), dp(ctx, 7), dp(ctx, 12), dp(ctx, 7));
        tv.setLayoutParams(matchWrap(0, dp(ctx, 8)));
        return tv;
    }

    public static LinearLayout card(Context ctx) {
        LinearLayout ll = new LinearLayout(ctx);
        ll.setOrientation(LinearLayout.VERTICAL);
        ll.setBackground(roundBg(SURFACE_CONTAINER_HIGHEST, dpF(ctx, 18f), dp(ctx, 1), 0x16FFFFFF));
        int p = dp(ctx, 13);
        ll.setPadding(p, p, p, p);
        ll.setLayoutParams(matchWrap(0, dp(ctx, 10)));
        return ll;
    }

    public static TextView pillButton(Context ctx, String text, int style, final View.OnClickListener onClick) {
        TextView btn = new TextView(ctx);
        btn.setText(text);
        btn.setAllCaps(false);
        btn.setTypeface(TF_BOLD);
        btn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
        btn.setGravity(Gravity.CENTER);
        btn.setSingleLine(true);
        btn.setEllipsize(TextUtils.TruncateAt.END);
        btn.setMinHeight(dp(ctx, 40));
        btn.setPadding(dp(ctx, 16), dp(ctx, 8), dp(ctx, 16), dp(ctx, 8));

        int bg;
        int fg;
        int stroke = 0;
        int strokePx = 0;
        int ripple = 0x33FFFFFF;
        if (style == BTN_PRIMARY) {
            bg = primaryColor(ctx);
            fg = onPrimaryColor(ctx);
            ripple = 0x33000000;
        } else if (style == BTN_DANGER) {
            bg = ERROR_CONTAINER;
            fg = ON_ERROR_CONTAINER;
        } else if (style == BTN_OUTLINED) {
            bg = 0x00000000;
            fg = primaryColor(ctx);
            stroke = OUTLINE;
            strokePx = dp(ctx, 1);
        } else {
            bg = SURFACE_VARIANT;
            fg = ON_SURFACE;
        }
        btn.setTextColor(fg);
        btn.setBackground(rippleBg(bg, dpF(ctx, 999f), strokePx, stroke, ripple));
        btn.setClickable(true);
        btn.setFocusable(true);
        if (onClick != null) btn.setOnClickListener(onClick);
        return btn;
    }

    public static LinearLayout categoryTile(Context ctx, String title, String subtitle, String badge, View.OnClickListener onClick) {
        LinearLayout row = new LinearLayout(ctx);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        int p = dp(ctx, 14);
        row.setPadding(p, p, p, p);
        row.setBackground(rippleBg(SURFACE_CONTAINER_HIGHEST, dpF(ctx, 20f), dp(ctx, 1), 0x18FFFFFF, 0x26C9C4FF));
        row.setLayoutParams(matchWrap(0, dp(ctx, 8)));
        row.setClickable(true);
        row.setFocusable(true);
        if (onClick != null) row.setOnClickListener(onClick);

        LinearLayout texts = new LinearLayout(ctx);
        texts.setOrientation(LinearLayout.VERTICAL);
        texts.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        TextView t = new TextView(ctx);
        t.setText(title);
        t.setTypeface(TF_BOLD);
        t.setTextColor(ON_SURFACE);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f);
        texts.addView(t);

        if (subtitle != null && !subtitle.isEmpty()) {
            TextView s = new TextView(ctx);
            s.setText(subtitle);
            s.setTypeface(TF_REGULAR);
            s.setTextColor(ON_SURFACE_VARIANT);
            s.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f);
            s.setPadding(0, dp(ctx, 2), 0, 0);
            texts.addView(s);
        }
        row.addView(texts);

        if (badge != null && !badge.isEmpty()) {
            TextView b = new TextView(ctx);
            b.setText(badge);
            b.setTypeface(TF_BOLD);
            b.setTextColor(onPrimaryContainerColor(ctx));
            b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f);
            b.setBackground(roundBg(primaryContainerColor(ctx), dpF(ctx, 999f), 0, 0));
            b.setPadding(dp(ctx, 10), dp(ctx, 4), dp(ctx, 10), dp(ctx, 4));
            LinearLayout.LayoutParams blp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            blp.setMargins(dp(ctx, 8), 0, dp(ctx, 6), 0);
            b.setLayoutParams(blp);
            row.addView(b);
        }

        TextView chev = new TextView(ctx);
        chev.setText("\u203A");
        chev.setTypeface(TF_BOLD);
        chev.setTextColor(ON_SURFACE_VARIANT);
        chev.setTextSize(TypedValue.COMPLEX_UNIT_SP, 20f);
        row.addView(chev);
        return row;
    }

    public static final class MaxHeightScrollView extends ScrollView {
        public MaxHeightScrollView(Context ctx) {
            super(ctx);
            setOverScrollMode(OVER_SCROLL_IF_CONTENT_SCROLLS);
            setVerticalScrollBarEnabled(true);
        }

        @Override
        protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
            int maxH = Math.round(getResources().getDisplayMetrics().heightPixels * 0.56f);
            int mode = MeasureSpec.getMode(heightMeasureSpec);
            int size = MeasureSpec.getSize(heightMeasureSpec);
            if (mode == MeasureSpec.UNSPECIFIED || size > maxH) {
                heightMeasureSpec = MeasureSpec.makeMeasureSpec(maxH, MeasureSpec.AT_MOST);
            }
            super.onMeasure(widthMeasureSpec, heightMeasureSpec);
        }
    }

    public interface OnSliderChangeListener {
        void onProgressChanged(SliderView slider, int progress, boolean fromUser);
        void onStopTrackingTouch(SliderView slider);
    }

    public static final class SliderView extends View {
        private int max = 100;
        private int progress = 0;
        private boolean dragging = false;
        private OnSliderChangeListener listener;

        private final Paint trackBgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint trackActivePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint handlePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint stopDotPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF tmpRect = new RectF();

        private final float trackH;
        private final float handleW;
        private final float handleDragW;
        private final float handleH;
        private final float handleGap;
        private final float dotR;
        private final float padX;

        public SliderView(Context ctx) {
            super(ctx);
            trackH = dpF(ctx, 16f);
            handleW = dpF(ctx, 4.5f);
            handleDragW = dpF(ctx, 6.0f);
            handleH = dpF(ctx, 26f);
            handleGap = dpF(ctx, 4.0f);
            dotR = dpF(ctx, 2.2f);
            padX = dpF(ctx, 6f);

            trackBgPaint.setColor(SURFACE_VARIANT);
            trackActivePaint.setColor(activeTrackColor(ctx));
            handlePaint.setColor(0xFFF3EFF8);
            stopDotPaint.setColor(0x88C5BFCF);
            setMinimumHeight(dp(ctx, 36));
        }

        public void setMax(int max) {
            this.max = Math.max(1, max);
            if (this.progress > this.max) this.progress = this.max;
            invalidate();
        }

        public int getMax() {
            return max;
        }

        public void setProgress(int progress) {
            int cl = Math.max(0, Math.min(max, progress));
            if (cl != this.progress) {
                this.progress = cl;
                invalidate();
                if (listener != null) listener.onProgressChanged(this, this.progress, false);
            } else {
                invalidate();
            }
        }

        public int getProgress() {
            return progress;
        }

        public void setOnSliderChangeListener(OnSliderChangeListener l) {
            this.listener = l;
        }

        @Override
        protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
            int desiredH = dp(getContext(), 38);
            int w = MeasureSpec.getSize(widthMeasureSpec);
            int h = resolveSize(desiredH, heightMeasureSpec);
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            float w = getWidth();
            float h = getHeight();
            if (w <= padX * 2f + 10f) return;

            float cy = h * 0.5f;
            float left = padX;
            float right = w - padX;
            float span = right - left;
            float frac = (float) progress / (float) max;
            float hx = left + span * frac;

            float hw = dragging ? handleDragW : handleW;
            float halfHw = hw * 0.5f;
            float halfTh = trackH * 0.5f;
            float trackRadius = halfTh;

            float activeEnd = hx - halfHw - handleGap;
            if (activeEnd > left + 2f) {
                tmpRect.set(left, cy - halfTh, Math.min(right, activeEnd), cy + halfTh);
                canvas.drawRoundRect(tmpRect, trackRadius, trackRadius, trackActivePaint);
            }

            float inactiveStart = hx + halfHw + handleGap;
            if (right - inactiveStart > 2f) {
                tmpRect.set(Math.max(left, inactiveStart), cy - halfTh, right, cy + halfTh);
                canvas.drawRoundRect(tmpRect, trackRadius, trackRadius, trackBgPaint);
                if (right - dotR * 3f > inactiveStart + dotR * 2f) {
                    canvas.drawCircle(right - halfTh, cy, dotR, stopDotPaint);
                }
            }

            float halfHh = handleH * 0.5f;
            tmpRect.set(hx - halfHw, cy - halfHh, hx + halfHw, cy + halfHh);
            canvas.drawRoundRect(tmpRect, halfHw, halfHw, handlePaint);
        }

        private void updateFromTouch(float x) {
            float left = padX;
            float right = getWidth() - padX;
            float span = Math.max(1f, right - left);
            float frac = Math.max(0f, Math.min(1f, (x - left) / span));
            int next = Math.round(frac * max);
            if (next != progress) {
                progress = next;
                invalidate();
                if (listener != null) listener.onProgressChanged(this, progress, true);
            }
        }

        @Override
        public boolean onTouchEvent(MotionEvent event) {
            int act = event.getActionMasked();
            if (act == MotionEvent.ACTION_DOWN) {
                dragging = true;
                if (getParent() != null) getParent().requestDisallowInterceptTouchEvent(true);
                updateFromTouch(event.getX());
                invalidate();
                return true;
            } else if (act == MotionEvent.ACTION_MOVE) {
                updateFromTouch(event.getX());
                return true;
            } else if (act == MotionEvent.ACTION_UP || act == MotionEvent.ACTION_CANCEL) {
                dragging = false;
                invalidate();
                if (listener != null) listener.onStopTrackingTouch(this);
                return true;
            }
            return super.onTouchEvent(event);
        }
    }

    public static final class SliderHolder {
        public final LinearLayout card;
        public final TextView label;
        public final SliderView slider;

        SliderHolder(LinearLayout card, TextView label, SliderView slider) {
            this.card = card;
            this.label = label;
            this.slider = slider;
        }
    }

    public static SliderHolder sliderCard(Context ctx, String initialText, int max, int progress, OnSliderChangeListener l) {
        LinearLayout c = card(ctx);
        TextView tv = new TextView(ctx);
        tv.setText(initialText);
        tv.setTypeface(TF_MEDIUM);
        tv.setTextColor(ON_SURFACE);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f);
        tv.setPadding(dp(ctx, 4), 0, dp(ctx, 4), dp(ctx, 4));
        c.addView(tv);

        SliderView sv = new SliderView(ctx);
        sv.setMax(max);
        sv.setProgress(progress);
        sv.setOnSliderChangeListener(l);
        c.addView(sv);
        return new SliderHolder(c, tv, sv);
    }

    public interface OnCheckedListener {
        void onCheckedChanged(SwitchRow row, boolean isChecked);
    }

    public static final class SwitchToggle extends View {
        private boolean checked = false;
        private float anim = 0f;
        private ValueAnimator animator;

        private final int onTrack;
        private final int onThumb;
        private final int offTrack = 0xFF363342;
        private final int offOutline = 0xFF8D889D;
        private final int offThumb = 0xFFA29CB2;

        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint checkPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF rect = new RectF();
        private final Path checkPath = new Path();

        public SwitchToggle(Context ctx) {
            super(ctx);
            onTrack = primaryColor(ctx);
            onThumb = onPrimaryColor(ctx);
            checkPaint.setStyle(Paint.Style.STROKE);
            checkPaint.setStrokeCap(Paint.Cap.ROUND);
            checkPaint.setStrokeJoin(Paint.Join.ROUND);
            checkPaint.setStrokeWidth(dpF(ctx, 2.2f));
            checkPaint.setColor(onTrack);
        }

        public void setChecked(boolean c, boolean animate) {
            if (checked == c && !animate) {
                anim = c ? 1f : 0f;
                invalidate();
                return;
            }
            checked = c;
            if (animator != null) animator.cancel();
            if (!animate) {
                anim = c ? 1f : 0f;
                invalidate();
                return;
            }
            animator = ValueAnimator.ofFloat(anim, c ? 1f : 0f);
            animator.setDuration(150);
            animator.setInterpolator(new DecelerateInterpolator());
            animator.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() {
                @Override public void onAnimationUpdate(ValueAnimator va) {
                    anim = (Float) va.getAnimatedValue();
                    invalidate();
                }
            });
            animator.start();
        }

        public boolean isChecked() {
            return checked;
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            setMeasuredDimension(dp(getContext(), 52), dp(getContext(), 32));
        }

        private int lerpColor(int a, int b, float t) {
            int ar = Color.red(a), ag = Color.green(a), ab = Color.blue(a);
            int br = Color.red(b), bg = Color.green(b), bb = Color.blue(b);
            return Color.rgb(
                Math.round(ar + (br - ar) * t),
                Math.round(ag + (bg - ag) * t),
                Math.round(ab + (bb - ab) * t)
            );
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            float w = getWidth();
            float h = getHeight();
            float r = h * 0.5f;

            paint.setStyle(Paint.Style.FILL);
            paint.setColor(lerpColor(offTrack, onTrack, anim));
            rect.set(0f, 0f, w, h);
            canvas.drawRoundRect(rect, r, r, paint);

            if (anim < 0.99f) {
                float strokeW = dpF(getContext(), 1.8f);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(strokeW);
                paint.setColor(offOutline);
                paint.setAlpha(Math.round((1f - anim) * 255f));
                rect.set(strokeW * 0.5f, strokeW * 0.5f, w - strokeW * 0.5f, h - strokeW * 0.5f);
                canvas.drawRoundRect(rect, r, r, paint);
                paint.setAlpha(255);
            }

            float thumbR = dpF(getContext(), 8f + 4f * anim);
            float startCx = h * 0.5f;
            float endCx = w - h * 0.5f;
            float cx = startCx + (endCx - startCx) * anim;
            float cy = h * 0.5f;

            paint.setStyle(Paint.Style.FILL);
            paint.setColor(lerpColor(offThumb, onThumb, anim));
            canvas.drawCircle(cx, cy, thumbR, paint);

            if (anim > 0.35f) {
                checkPaint.setAlpha(Math.round(((anim - 0.35f) / 0.65f) * 255f));
                float s = dpF(getContext(), 5f);
                checkPath.reset();
                checkPath.moveTo(cx - s * 0.85f, cy + s * 0.05f);
                checkPath.lineTo(cx - s * 0.15f, cy + s * 0.72f);
                checkPath.lineTo(cx + s * 0.90f, cy - s * 0.55f);
                canvas.drawPath(checkPath, checkPaint);
            }
        }
    }

    public static final class SwitchRow extends LinearLayout {
        private final SwitchToggle toggle;
        private OnCheckedListener listener;

        public SwitchRow(Context ctx, String title, String subtitle, boolean checked) {
            super(ctx);
            setOrientation(HORIZONTAL);
            setGravity(Gravity.CENTER_VERTICAL);
            int p = dp(ctx, 13);
            setPadding(p, dp(ctx, 11), p, dp(ctx, 11));
            setBackground(rippleBg(SURFACE_CONTAINER_HIGHEST, dpF(ctx, 18f), dp(ctx, 1), 0x16FFFFFF, 0x24C9C4FF));
            setLayoutParams(matchWrap(0, dp(ctx, 8)));
            setClickable(true);
            setFocusable(true);

            LinearLayout texts = new LinearLayout(ctx);
            texts.setOrientation(VERTICAL);
            texts.setLayoutParams(new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

            TextView tv = new TextView(ctx);
            tv.setText(title);
            tv.setTypeface(TF_MEDIUM);
            tv.setTextColor(ON_SURFACE);
            tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f);
            texts.addView(tv);

            if (subtitle != null && !subtitle.isEmpty()) {
                TextView stv = new TextView(ctx);
                stv.setText(subtitle);
                stv.setTypeface(TF_REGULAR);
                stv.setTextColor(ON_SURFACE_VARIANT);
                stv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f);
                stv.setPadding(0, dp(ctx, 2), 0, 0);
                texts.addView(stv);
            }
            addView(texts);

            toggle = new SwitchToggle(ctx);
            toggle.setChecked(checked, false);
            LayoutParams tlp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
            tlp.setMargins(dp(ctx, 12), 0, 0, 0);
            addView(toggle, tlp);

            setOnClickListener(new OnClickListener() {
                @Override public void onClick(View v) {
                    boolean next = !toggle.isChecked();
                    toggle.setChecked(next, true);
                    try { performHapticFeedback(HapticFeedbackConstants.CONTEXT_CLICK); } catch (Throwable ignored) { }
                    if (listener != null) listener.onCheckedChanged(SwitchRow.this, next);
                }
            });
        }

        public boolean isChecked() {
            return toggle.isChecked();
        }

        public void setChecked(boolean checked) {
            toggle.setChecked(checked, false);
        }

        public void setOnCheckedChangeListener(OnCheckedListener l) {
            this.listener = l;
        }
    }

    public interface OnPickerSelectListener {
        void onSelected(PickerRow picker, int position);
    }

    public static final class PickerRow extends LinearLayout {
        private final String title;
        private final String[] items;
        private int selectedPos;
        private final TextView valueTv;
        private OnPickerSelectListener listener;

        public PickerRow(final Context ctx, final String title, final String[] items, int initPos) {
            super(ctx);
            this.title = title;
            this.items = (items != null && items.length > 0) ? items : new String[] { "" };
            this.selectedPos = Math.max(0, Math.min(this.items.length - 1, initPos));

            setOrientation(HORIZONTAL);
            setGravity(Gravity.CENTER_VERTICAL);
            int px = dp(ctx, 14);
            int py = dp(ctx, 10);
            setPadding(px, py, px, py);
            setBackground(rippleBg(SURFACE_CONTAINER_HIGHEST, dpF(ctx, 16f), dp(ctx, 1), OUTLINE, 0x26C9C4FF));
            setLayoutParams(matchWrap(0, dp(ctx, 8)));
            setClickable(true);
            setFocusable(true);

            LinearLayout texts = new LinearLayout(ctx);
            texts.setOrientation(VERTICAL);
            texts.setLayoutParams(new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

            TextView lbl = new TextView(ctx);
            lbl.setText(title);
            lbl.setTypeface(TF_REGULAR);
            lbl.setTextColor(ON_SURFACE_VARIANT);
            lbl.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f);
            texts.addView(lbl);

            valueTv = new TextView(ctx);
            valueTv.setText(this.items[this.selectedPos]);
            valueTv.setTypeface(TF_MEDIUM);
            valueTv.setTextColor(ON_SURFACE);
            valueTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f);
            valueTv.setPadding(0, dp(ctx, 2), 0, 0);
            texts.addView(valueTv);
            addView(texts);

            TextView chev = new TextView(ctx);
            chev.setText("\u25BE");
            chev.setTypeface(TF_BOLD);
            chev.setTextColor(primaryColor(ctx));
            chev.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16f);
            LayoutParams clp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
            clp.setMargins(dp(ctx, 8), 0, 0, 0);
            addView(chev, clp);

            setOnClickListener(new OnClickListener() {
                @Override public void onClick(View v) {
                    new M3DialogBuilder(ctx)
                        .setTitle(PickerRow.this.title)
                        .setSingleChoiceItems(PickerRow.this.items, selectedPos, new DialogInterface.OnClickListener() {
                            @Override public void onClick(DialogInterface d, int which) {
                                setSelection(which);
                                d.dismiss();
                                if (listener != null) listener.onSelected(PickerRow.this, which);
                            }
                        })
                        .setNegativeButton("OK", null)
                        .show();
                }
            });
        }

        public int getSelectedItemPosition() {
            return selectedPos;
        }

        public void setSelection(int pos) {
            selectedPos = Math.max(0, Math.min(items.length - 1, pos));
            valueTv.setText(items[selectedPos]);
        }

        public void setOnSelectedListener(OnPickerSelectListener l) {
            this.listener = l;
        }
    }

    public interface OnSegmentListener {
        void onSegmentSelected(int index);
    }

    public static final class SegmentedGroup extends LinearLayout {
        private final TextView[] btns;
        private int selected = -1;
        private OnSegmentListener listener;

        public SegmentedGroup(final Context ctx, String[] labels) {
            super(ctx);
            setOrientation(HORIZONTAL);
            setLayoutParams(matchWrap(0, dp(ctx, 10)));
            btns = new TextView[labels.length];
            int gap = dp(ctx, 4);
            for (int i = 0; i < labels.length; i++) {
                final int idx = i;
                TextView tv = new TextView(ctx);
                tv.setText(labels[i]);
                tv.setAllCaps(false);
                tv.setTypeface(TF_BOLD);
                tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f);
                tv.setGravity(Gravity.CENTER);
                tv.setSingleLine(true);
                tv.setEllipsize(TextUtils.TruncateAt.END);
                tv.setMinHeight(dp(ctx, 42));
                tv.setPadding(dp(ctx, 10), dp(ctx, 8), dp(ctx, 10), dp(ctx, 8));
                LayoutParams lp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
                lp.setMargins(i == 0 ? 0 : gap / 2, 0, i == labels.length - 1 ? 0 : gap / 2, 0);
                tv.setLayoutParams(lp);
                tv.setClickable(true);
                tv.setFocusable(true);
                tv.setOnClickListener(new OnClickListener() {
                    @Override public void onClick(View v) {
                        setSelectedIndex(idx);
                        if (listener != null) listener.onSegmentSelected(idx);
                    }
                });
                btns[i] = tv;
                addView(tv);
            }
            refreshStyles();
        }

        public void setSelectedIndex(int idx) {
            selected = idx;
            refreshStyles();
        }

        public void setOnSegmentListener(OnSegmentListener l) {
            this.listener = l;
        }

        private void refreshStyles() {
            Context ctx = getContext();
            float outer = dpF(ctx, 20f);
            float inner = dpF(ctx, 7f);
            float pill = dpF(ctx, 999f);
            int pCol = primaryColor(ctx);
            int onP = onPrimaryColor(ctx);
            for (int i = 0; i < btns.length; i++) {
                TextView tv = btns[i];
                if (i == selected) {
                    tv.setTextColor(onP);
                    tv.setBackground(rippleBg(pCol, pill, 0, 0, 0x33000000));
                } else {
                    float lR = (i == 0) ? outer : inner;
                    float rR = (i == btns.length - 1) ? outer : inner;
                    float[] rad = new float[] { lR, lR, rR, rR, rR, rR, lR, lR };
                    tv.setTextColor(ON_SURFACE);
                    tv.setBackground(rippleRadiiBg(SURFACE_VARIANT, rad, dp(ctx, 1), 0x18FFFFFF, 0x26C9C4FF));
                }
            }
        }
    }

    public static final class TextFieldBox extends LinearLayout {
        public final EditText editText;

        public TextFieldBox(final Context ctx, String label, String initialValue) {
            super(ctx);
            setOrientation(VERTICAL);
            int px = dp(ctx, 14);
            int py = dp(ctx, 8);
            setPadding(px, py, px, py);
            setBackground(roundBg(SURFACE_CONTAINER_HIGHEST, dpF(ctx, 16f), dp(ctx, 1), OUTLINE));
            setLayoutParams(matchWrap(0, dp(ctx, 10)));

            TextView lbl = new TextView(ctx);
            lbl.setText(label);
            lbl.setTypeface(TF_REGULAR);
            lbl.setTextColor(ON_SURFACE_VARIANT);
            lbl.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f);
            addView(lbl);

            editText = new EditText(ctx);
            editText.setInputType(InputType.TYPE_CLASS_TEXT);
            editText.setText(initialValue);
            editText.setTypeface(TF_MEDIUM);
            editText.setTextColor(ON_SURFACE);
            editText.setHintTextColor(0xFF8C879C);
            editText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15.5f);
            editText.setBackground(null);
            editText.setPadding(0, dp(ctx, 4), 0, dp(ctx, 2));
            editText.setOnFocusChangeListener(new OnFocusChangeListener() {
                @Override public void onFocusChange(View v, boolean hasFocus) {
                    setBackground(roundBg(
                        SURFACE_CONTAINER_HIGHEST,
                        dpF(ctx, 16f),
                        dp(ctx, hasFocus ? 1.5f : 1f),
                        hasFocus ? primaryColor(ctx) : OUTLINE
                    ));
                }
            });
            addView(editText);
        }
    }

    public static final class M3DialogBuilder {
        private final Context ctx;
        private String title;
        private String subtitle;
        private String message;
        private View customView;
        private String[] singleItems;
        private int singleChecked = 0;
        private DialogInterface.OnClickListener singleListener;
        private boolean cancelable = true;

        private String posText, negText, neuText;
        private DialogInterface.OnClickListener posL, negL, neuL;
        private DialogInterface.OnCancelListener cancelL;

        public M3DialogBuilder(Context ctx) {
            this.ctx = ctx;
        }

        public M3DialogBuilder setTitle(String t) { this.title = t; return this; }
        public M3DialogBuilder setSubtitle(String s) { this.subtitle = s; return this; }
        public M3DialogBuilder setMessage(String m) { this.message = m; return this; }
        public M3DialogBuilder setView(View v) { this.customView = v; return this; }
        public M3DialogBuilder setCancelable(boolean c) { this.cancelable = c; return this; }

        public M3DialogBuilder setSingleChoiceItems(String[] items, int checkedItem, DialogInterface.OnClickListener l) {
            this.singleItems = items;
            this.singleChecked = checkedItem;
            this.singleListener = l;
            return this;
        }

        public M3DialogBuilder setPositiveButton(String text, DialogInterface.OnClickListener l) {
            this.posText = text; this.posL = l; return this;
        }

        public M3DialogBuilder setNegativeButton(String text, DialogInterface.OnClickListener l) {
            this.negText = text; this.negL = l; return this;
        }

        public M3DialogBuilder setNeutralButton(String text, DialogInterface.OnClickListener l) {
            this.neuText = text; this.neuL = l; return this;
        }

        public M3DialogBuilder setOnCancelListener(DialogInterface.OnCancelListener l) {
            this.cancelL = l; return this;
        }

        private static boolean isDangerLabel(String s) {
            if (s == null) return false;
            String lo = s.toLowerCase(java.util.Locale.US);
            return lo.contains("сброс") || lo.contains("reset") || lo.contains("удал") || lo.contains("delete") || lo.contains("скрыть") || lo.contains("hide");
        }

        public Dialog create() {
            final Dialog dlg = new Dialog(ctx);
            dlg.requestWindowFeature(Window.FEATURE_NO_TITLE);
            dlg.setCancelable(cancelable);
            dlg.setCanceledOnTouchOutside(cancelable);
            if (cancelL != null) dlg.setOnCancelListener(cancelL);

            LinearLayout root = new LinearLayout(ctx);
            root.setOrientation(LinearLayout.VERTICAL);
            root.setBackground(roundBg(SURFACE_CONTAINER_HIGH, dpF(ctx, 28f), dp(ctx, 1), OUTLINE_SUBTLE));
            int hPad = dp(ctx, 20);
            root.setPadding(hPad, dp(ctx, 20), hPad, dp(ctx, 16));

            if (title != null && !title.isEmpty()) {
                TextView tv = titleText(ctx, title);
                tv.setPadding(dp(ctx, 2), 0, dp(ctx, 2), dp(ctx, subtitle != null ? 4 : 12));
                root.addView(tv);
            }
            if (subtitle != null && !subtitle.isEmpty()) {
                TextView stv = captionText(ctx, subtitle);
                stv.setPadding(dp(ctx, 2), 0, dp(ctx, 2), dp(ctx, 12));
                root.addView(stv);
            }

            MaxHeightScrollView scroller = new MaxHeightScrollView(ctx);
            LinearLayout body = new LinearLayout(ctx);
            body.setOrientation(LinearLayout.VERTICAL);
            scroller.addView(body);

            if (message != null && !message.isEmpty()) {
                TextView mtv = bodyText(ctx, message);
                mtv.setPadding(dp(ctx, 2), dp(ctx, 2), dp(ctx, 2), dp(ctx, 6));
                body.addView(mtv);
            }

            if (singleItems != null && singleItems.length > 0) {
                final int[] selHolder = new int[] { singleChecked };
                final LinearLayout[] rows = new LinearLayout[singleItems.length];
                final RadioCircle[] radios = new RadioCircle[singleItems.length];
                for (int i = 0; i < singleItems.length; i++) {
                    final int idx = i;
                    LinearLayout row = new LinearLayout(ctx);
                    row.setOrientation(LinearLayout.HORIZONTAL);
                    row.setGravity(Gravity.CENTER_VERTICAL);
                    int rp = dp(ctx, 14);
                    row.setPadding(rp, dp(ctx, 12), rp, dp(ctx, 12));
                    row.setLayoutParams(matchWrap(0, dp(ctx, 8)));
                    row.setClickable(true);
                    row.setFocusable(true);

                    RadioCircle rc = new RadioCircle(ctx, i == singleChecked);
                    LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                    rlp.setMargins(0, 0, dp(ctx, 12), 0);
                    row.addView(rc, rlp);

                    TextView itv = bodyText(ctx, singleItems[i]);
                    itv.setTypeface(i == singleChecked ? TF_BOLD : TF_MEDIUM);
                    itv.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
                    row.addView(itv);

                    rows[i] = row;
                    radios[i] = rc;
                    row.setOnClickListener(new View.OnClickListener() {
                        @Override public void onClick(View v) {
                            selHolder[0] = idx;
                            for (int j = 0; j < rows.length; j++) {
                                boolean on = (j == idx);
                                radios[j].setSelectedState(on);
                                rows[j].setBackground(rippleBg(
                                    on ? primaryContainerColor(ctx) : SURFACE_CONTAINER_HIGHEST,
                                    dpF(ctx, 18f),
                                    dp(ctx, on ? 1.5f : 1f),
                                    on ? primaryColor(ctx) : 0x16FFFFFF,
                                    0x26C9C4FF
                                ));
                            }
                            if (singleListener != null) singleListener.onClick(dlg, idx);
                        }
                    });
                    boolean on = (i == singleChecked);
                    row.setBackground(rippleBg(
                        on ? primaryContainerColor(ctx) : SURFACE_CONTAINER_HIGHEST,
                        dpF(ctx, 18f),
                        dp(ctx, on ? 1.5f : 1f),
                        on ? primaryColor(ctx) : 0x16FFFFFF,
                        0x26C9C4FF
                    ));
                    body.addView(row);
                }
            }

            if (customView != null) {
                if (customView.getParent() instanceof ViewGroup) {
                    ((ViewGroup) customView.getParent()).removeView(customView);
                }
                body.addView(customView);
            }

            root.addView(scroller);

            if (posText != null || negText != null || neuText != null) {
                LinearLayout footer = new LinearLayout(ctx);
                footer.setOrientation(LinearLayout.HORIZONTAL);
                footer.setGravity(Gravity.CENTER_VERTICAL);
                footer.setPadding(0, dp(ctx, 14), 0, 0);

                if (neuText != null) {
                    int nStyle = isDangerLabel(neuText) ? BTN_DANGER : BTN_TONAL;
                    TextView nBtn = pillButton(ctx, neuText, nStyle, new View.OnClickListener() {
                        @Override public void onClick(View v) {
                            dlg.dismiss();
                            if (neuL != null) neuL.onClick(dlg, DialogInterface.BUTTON_NEUTRAL);
                        }
                    });
                    footer.addView(nBtn);
                }

                View spacer = new View(ctx);
                spacer.setLayoutParams(new LinearLayout.LayoutParams(0, 1, 1f));
                footer.addView(spacer);

                if (negText != null) {
                    TextView cBtn = pillButton(ctx, negText, BTN_TONAL, new View.OnClickListener() {
                        @Override public void onClick(View v) {
                            dlg.dismiss();
                            if (negL != null) negL.onClick(dlg, DialogInterface.BUTTON_NEGATIVE);
                        }
                    });
                    LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                    clp.setMargins(dp(ctx, 8), 0, 0, 0);
                    footer.addView(cBtn, clp);
                }

                if (posText != null) {
                    TextView pBtn = pillButton(ctx, posText, BTN_PRIMARY, new View.OnClickListener() {
                        @Override public void onClick(View v) {
                            dlg.dismiss();
                            if (posL != null) posL.onClick(dlg, DialogInterface.BUTTON_POSITIVE);
                        }
                    });
                    LinearLayout.LayoutParams plp = new LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                    plp.setMargins(dp(ctx, 8), 0, 0, 0);
                    footer.addView(pBtn, plp);
                }

                root.addView(footer);
            }

            dlg.setContentView(root);
            Window w = dlg.getWindow();
            if (w != null) {
                w.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
                w.addFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
                w.setDimAmount(0.64f);
                w.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE
                    | WindowManager.LayoutParams.SOFT_INPUT_STATE_HIDDEN);
                DisplayMetrics dm = ctx.getResources().getDisplayMetrics();
                int targetW = Math.min(dp(ctx, 520), Math.round(dm.widthPixels * 0.86f));
                w.setLayout(targetW, WindowManager.LayoutParams.WRAP_CONTENT);
            }
            return dlg;
        }

        public Dialog show() {
            Dialog d = create();
            d.show();
            return d;
        }
    }

    private static final class RadioCircle extends View {
        private boolean selected;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final int pCol;

        RadioCircle(Context ctx, boolean selected) {
            super(ctx);
            this.selected = selected;
            this.pCol = primaryColor(ctx);
        }

        void setSelectedState(boolean s) {
            this.selected = s;
            invalidate();
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            int s = dp(getContext(), 22);
            setMeasuredDimension(s, s);
        }

        @Override
        protected void onDraw(Canvas canvas) {
            float cx = getWidth() * 0.5f;
            float cy = getHeight() * 0.5f;
            float r = dpF(getContext(), 9f);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(dpF(getContext(), 2f));
            paint.setColor(selected ? pCol : ON_SURFACE_VARIANT);
            canvas.drawCircle(cx, cy, r, paint);
            if (selected) {
                paint.setStyle(Paint.Style.FILL);
                canvas.drawCircle(cx, cy, dpF(getContext(), 4.8f), paint);
            }
        }
    }
}
