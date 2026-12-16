package com.hcu.port;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * Tactical lower-screen HUD styled after Hard Corps: Uprising's military green
 * interface: live guest/renderer telemetry, full-body character & palette roster,
 * and input layout status. Values arrive from {@code MainActivity.nativeGetStats()} at 4 Hz.
 */
final class SecondScreenPanel extends LinearLayout {
    private static final int BG_TOP = 0xFF0A120E;
    private static final int BG_BOT = 0xFF050907;
    private static final int GREEN_DEEP = 0xFF0E8F4B;
    private static final int GREEN = 0xFF1CE87A;
    private static final int GREEN_BRIGHT = 0xFF8AFFB8;
    private static final int AMBER = 0xFFFFB830;
    private static final int TEXT = 0xFFEFF8F2;
    private static final int MUTED = 0xFF729482;
    private static final int STEEL = 0xFF284236;

    private final CharacterBar characters;
    private final LinearLayout grid;
    private final LinearLayout metrics;
    private final TextView stateChip;
    private final TextView fpsValue;
    private final Spark spark;
    private final TextView gpuValue;
    private final TextView cpuValue;
    private final TextView frameValue;
    private final TextView loadValue;
    private final TextView drawValue;
    private final TextView resourceValue;
    private final TextView layoutValue;

    private final Paint bgPaint = new Paint();
    private final Paint hatchPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint topBarPaint = new Paint();

    SecondScreenPanel(Context context) {
        super(context);
        setOrientation(VERTICAL);
        setWillNotDraw(false);
        setPadding(dp(16), dp(10), dp(16), dp(8));

        hatchPaint.setColor(0x0C28F088);
        hatchPaint.setStrokeWidth(dp(1));

        // Header bar
        LinearLayout header = new LinearLayout(context);
        header.setOrientation(HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        addView(header, match());

        TextView emblem = new TextView(context);
        emblem.setText("HC");
        emblem.setTextSize(11);
        emblem.setTextColor(0xFF04140B);
        emblem.setTypeface(Typeface.create(Typeface.DEFAULT, Typeface.BOLD_ITALIC));
        emblem.setPadding(dp(7), dp(2), dp(8), dp(2));
        emblem.setBackground(new ChamferDrawable(GREEN, GREEN_BRIGHT, dp(5), dp(1)));
        LayoutParams emblemParams = wrap();
        emblemParams.rightMargin = dp(8);
        header.addView(emblem, emblemParams);

        TextView title = new TextView(context);
        title.setText("HARD CORPS: UPRISING");
        title.setTextSize(14);
        title.setLetterSpacing(0.10f);
        title.setTextColor(TEXT);
        title.setTypeface(Typeface.create(Typeface.DEFAULT, Typeface.BOLD_ITALIC));
        header.addView(title, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        stateChip = new TextView(context);
        stateChip.setTextSize(10);
        stateChip.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        stateChip.setLetterSpacing(0.08f);
        stateChip.setPadding(dp(10), dp(3), dp(10), dp(3));
        header.addView(stateChip);

        // Tactical hairline divider under header
        View headerRule = new RuleView(context);
        LayoutParams ruleParams = new LayoutParams(LayoutParams.MATCH_PARENT, dp(2));
        ruleParams.topMargin = dp(5);
        addView(headerRule, ruleParams);

        // FPS & oscilloscope strip
        metrics = new LinearLayout(context);
        metrics.setOrientation(HORIZONTAL);
        metrics.setGravity(Gravity.CENTER_VERTICAL);
        metrics.setPadding(0, dp(6), 0, dp(6));
        addView(metrics, match());

        fpsValue = new TextView(context);
        fpsValue.setTextSize(36);
        fpsValue.setTextColor(TEXT);
        fpsValue.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        fpsValue.setIncludeFontPadding(false);
        metrics.addView(fpsValue);

        LinearLayout fpsLabels = new LinearLayout(context);
        fpsLabels.setOrientation(VERTICAL);
        fpsLabels.setPadding(dp(6), 0, dp(14), 0);
        metrics.addView(fpsLabels);
        TextView unit = new TextView(context);
        unit.setText("FPS");
        unit.setTextSize(13);
        unit.setTextColor(GREEN);
        unit.setTypeface(Typeface.DEFAULT_BOLD);
        fpsLabels.addView(unit);
        TextView caption = new TextView(context);
        caption.setText("近 3 秒帧率");
        caption.setTextSize(9);
        caption.setTypeface(Typeface.DEFAULT_BOLD);
        caption.setTextColor(MUTED);
        fpsLabels.addView(caption);

        spark = new Spark(context);
        metrics.addView(spark, new LayoutParams(0, dp(50), 1f));

        // Telemetry grid inside chamfered gunmetal-green HUD panel
        grid = new LinearLayout(context);
        grid.setOrientation(VERTICAL);
        grid.setBackground(new ChamferDrawable(0xFF0D1712, STEEL, dp(10), dp(1)));
        grid.setPadding(dp(14), dp(4), dp(14), dp(4));
        LayoutParams gridParams = match();
        gridParams.bottomMargin = dp(4);
        addView(grid, gridParams);

        LinearLayout row = new LinearLayout(context);
        row.setOrientation(HORIZONTAL);
        grid.addView(row, match());
        gpuValue = addMetric(row, "GPU 耗时");
        cpuValue = addMetric(row, "CPU 主线程");
        frameValue = addMetric(row, "整帧耗时");

        View midDivider = new View(context);
        midDivider.setBackgroundColor(0x2228F088);
        grid.addView(midDivider, new LayoutParams(LayoutParams.MATCH_PARENT, dp(1)));

        LinearLayout row2 = new LinearLayout(context);
        row2.setOrientation(HORIZONTAL);
        grid.addView(row2, match());
        loadValue = addMetric(row2, "进程 CPU");
        drawValue = addMetric(row2, "绘制调用");
        resourceValue = addMetric(row2, "纹理 / 管线");

        // Hero section: 5 full-body tactical character cards + 7-color palette bar
        characters = new CharacterBar(context);
        addView(characters, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));

        // Footer bar
        View footerRule = new RuleView(context);
        LayoutParams fRuleParams = new LayoutParams(LayoutParams.MATCH_PARENT, dp(2));
        fRuleParams.bottomMargin = dp(4);
        addView(footerRule, fRuleParams);

        LinearLayout footer = new LinearLayout(context);
        footer.setOrientation(HORIZONTAL);
        footer.setGravity(Gravity.CENTER_VERTICAL);
        addView(footer, match());

        TextView hint = new TextView(context);
        hint.setText("Select 切角色   ·   返回 菜单   ·   Start 开始游戏");
        hint.setTextSize(10);
        hint.setTypeface(Typeface.DEFAULT_BOLD);
        hint.setTextColor(MUTED);
        footer.addView(hint, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        layoutValue = new TextView(context);
        layoutValue.setTextSize(10);
        layoutValue.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        layoutValue.setTextColor(GREEN_BRIGHT);
        layoutValue.setPadding(dp(8), dp(2), dp(8), dp(2));
        layoutValue.setBackground(new ChamferDrawable(0xFF0E1D15, 0x801CE87A, dp(5), dp(1)));
        footer.addView(layoutValue);
    }

    @Override protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        if (w <= 0 || h <= 0) return;
        bgPaint.setShader(new LinearGradient(0, 0, 0, h, BG_TOP, BG_BOT, Shader.TileMode.CLAMP));
        topBarPaint.setShader(new LinearGradient(0, 0, w, 0, GREEN_DEEP, GREEN_BRIGHT, Shader.TileMode.CLAMP));
    }

    @Override protected void onDraw(Canvas canvas) {
        int w = getWidth();
        int h = getHeight();
        if (w <= 0 || h <= 0) return;
        canvas.drawRect(0, 0, w, h, bgPaint);

        // Subtle diagonal tactical hatch lines
        float step = dp(18);
        for (float x = -h; x < w + h; x += step) {
            canvas.drawLine(x, h, x + h * 0.55f, 0, hatchPaint);
        }
        // Signature tactical green top accent bar
        canvas.drawRect(0, 0, w, dp(3), topBarPaint);
        super.onDraw(canvas);
    }

    @Override protected void onMeasure(int width, int height) {
        int available = MeasureSpec.getSize(height);
        grid.setVisibility(available >= dp(480) ? VISIBLE : GONE);
        metrics.setVisibility(available >= dp(320) ? VISIBLE : GONE);
        super.onMeasure(width, height);
    }

    void apply(double[] sample) {
        boolean paused = sample.length > 6 && sample[6] != 0;
        characters.refresh(paused);
        double fps = sample[0];
        stateChip.setText(paused ? "状态 · 已暂停" : "状态 · 运行中");
        stateChip.setTextColor(paused ? AMBER : GREEN_BRIGHT);
        stateChip.setBackground(new ChamferDrawable(
                paused ? 0xFF281C0A : 0xFF0A2416,
                paused ? AMBER : GREEN,
                dp(6), dp(1)));
        fpsValue.setText(paused ? "--" : String.format(java.util.Locale.ROOT, "%.0f", fps));
        fpsValue.setTextColor(paused ? MUTED : TEXT);
        spark.add(paused ? 0 : (float) fps);
        gpuValue.setText(ms(sample[3]));
        cpuValue.setText(ms(sample[2]));
        frameValue.setText(ms(sample[1]));
        loadValue.setText(sample[4] < 0 ? "--" : String.format(java.util.Locale.ROOT, "%.0f%%", sample[4]));
        drawValue.setText(String.format(java.util.Locale.ROOT, "%.0f", sample[7]));
        resourceValue.setText(String.format(java.util.Locale.ROOT, "%.0f / %.0f", sample[8], sample[9]));
    }

    void setInputLayout(boolean nintendo) {
        layoutValue.setText(nintendo ? "按键 · 微软布局" : "按键 · 任天堂布局");
    }

    private static String ms(double value) {
        return value < 0 ? "--" : String.format(java.util.Locale.ROOT, "%.2f ms", value);
    }

    private TextView addMetric(LinearLayout row, String label) {
        LinearLayout cell = new LinearLayout(getContext());
        cell.setOrientation(VERTICAL);
        cell.setPadding(0, dp(4), 0, dp(4));
        row.addView(cell, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));
        TextView name = new TextView(getContext());
        name.setText(label);
        name.setTextSize(9);
        name.setLetterSpacing(0.08f);
        name.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        name.setTextColor(MUTED);
        cell.addView(name);
        TextView value = new TextView(getContext());
        value.setText("--");
        value.setTextSize(14);
        value.setTextColor(TEXT);
        value.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        cell.addView(value);
        return value;
    }

    private static LinearLayout.LayoutParams match() {
        return new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
    }

    private static LinearLayout.LayoutParams wrap() {
        return new LinearLayout.LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    /** Thin tactical divider with an emerald highlight segment on the left. */
    private static final class RuleView extends View {
        private final Paint base = new Paint();
        private final Paint accent = new Paint();

        RuleView(Context context) {
            super(context);
            base.setColor(0xFF1E362B);
            accent.setColor(GREEN);
        }

        @Override protected void onDraw(Canvas canvas) {
            int w = getWidth();
            int h = getHeight();
            canvas.drawRect(0, h * 0.5f, w, h, base);
            canvas.drawRect(0, 0, Math.min(w * 0.22f, 120f), h, accent);
        }
    }

    /** Angled-cut tactical HUD container background. */
    private static final class ChamferDrawable extends Drawable {
        private final float cut;
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint border = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();

        ChamferDrawable(int fillColor, int borderColor, float cut, float strokeWidth) {
            this.cut = cut;
            fill.setColor(fillColor);
            border.setStyle(Paint.Style.STROKE);
            border.setColor(borderColor);
            border.setStrokeWidth(strokeWidth);
        }

        @Override protected void onBoundsChange(Rect b) {
            super.onBoundsChange(b);
            float c = Math.min(cut, Math.min(b.width(), b.height()) * 0.45f);
            path.reset();
            path.moveTo(b.left, b.top);
            path.lineTo(b.right - c, b.top);
            path.lineTo(b.right, b.top + c);
            path.lineTo(b.right, b.bottom);
            path.lineTo(b.left + c, b.bottom);
            path.lineTo(b.left, b.bottom - c);
            path.close();
        }

        @Override public void draw(Canvas canvas) {
            if (getBounds().isEmpty()) return;
            canvas.drawPath(path, fill);
            canvas.drawPath(path, border);
        }

        @Override public void setAlpha(int alpha) { fill.setAlpha(alpha); border.setAlpha(alpha); }
        @Override public void setColorFilter(ColorFilter cf) { fill.setColorFilter(cf); }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** Tactical radar oscilloscope frame-rate trace, newest sample on the right. */
    private final class Spark extends View {
        private final float[] values = new float[72];
        private int count;
        private final Paint bg = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint border = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint grid = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path framePath = new Path();
        private final Path tracePath = new Path();

        Spark(Context context) {
            super(context);
            bg.setColor(0xFF08110C);
            border.setStyle(Paint.Style.STROKE);
            border.setStrokeWidth(dp(1));
            border.setColor(STEEL);
            line.setStyle(Paint.Style.STROKE);
            line.setStrokeWidth(dp(2));
            line.setStrokeJoin(Paint.Join.MITER);
            line.setColor(GREEN);
            fill.setStyle(Paint.Style.FILL);
            grid.setStyle(Paint.Style.STROKE);
            grid.setStrokeWidth(dp(1));
            grid.setColor(0x241CE87A);
        }

        @Override protected void onSizeChanged(int w, int h, int oldw, int oldh) {
            super.onSizeChanged(w, h, oldw, oldh);
            if (w <= 0 || h <= 0) return;
            float c = dp(8);
            framePath.reset();
            framePath.moveTo(0, 0);
            framePath.lineTo(w - c, 0);
            framePath.lineTo(w, c);
            framePath.lineTo(w, h);
            framePath.lineTo(c, h);
            framePath.lineTo(0, h - c);
            framePath.close();
            line.setShader(new LinearGradient(0, 0, w, 0, GREEN_DEEP, GREEN_BRIGHT, Shader.TileMode.CLAMP));
            fill.setShader(new LinearGradient(0, 0, 0, h, 0x481CE87A, 0x051CE87A, Shader.TileMode.CLAMP));
        }

        void add(float value) {
            if (count < values.length) {
                values[count++] = value;
            } else {
                System.arraycopy(values, 1, values, 0, values.length - 1);
                values[values.length - 1] = value;
            }
            invalidate();
        }

        @Override protected void onDraw(Canvas canvas) {
            int width = getWidth();
            int height = getHeight();
            if (width <= 0 || height <= 0) return;

            canvas.save();
            canvas.clipPath(framePath);
            canvas.drawPath(framePath, bg);

            for (int i = 1; i < 3; ++i) {
                float y = height * i / 3f;
                canvas.drawLine(0, y, width, y, grid);
            }
            for (int i = 1; i < 6; ++i) {
                float x = width * i / 6f;
                canvas.drawLine(x, 0, x, height, grid);
            }

            if (count >= 2) {
                float peak = 60f;
                for (int i = 0; i < count; ++i) peak = Math.max(peak, values[i]);
                float padTop = dp(4);
                float usableH = Math.max(1f, height - padTop);
                float step = width / (float) (values.length - 1);
                float offset = width - step * (count - 1);
                tracePath.reset();
                for (int i = 0; i < count; ++i) {
                    float x = offset + step * i;
                    float y = height - Math.min(values[i], peak) / peak * usableH;
                    if (i == 0) tracePath.moveTo(x, y);
                    else tracePath.lineTo(x, y);
                }
                canvas.drawPath(tracePath, line);
                tracePath.lineTo(offset + step * (count - 1), height);
                tracePath.lineTo(offset, height);
                tracePath.close();
                canvas.drawPath(tracePath, fill);
            }
            canvas.restore();
            canvas.drawPath(framePath, border);
        }
    }
}
