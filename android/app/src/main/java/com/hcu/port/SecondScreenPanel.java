package com.hcu.port;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * Content of the second screen: live guest/renderer metrics plus the port's
 * input state. Values arrive from {@code MainActivity.nativeGetStats()} at 4 Hz.
 */
final class SecondScreenPanel extends LinearLayout {
    private static final int BG = 0xFF12161A;
    private static final int CARD = 0xFF1B2126;
    private static final int ACCENT = 0xFFFF7A18;
    private static final int TEXT = 0xFFEDEFF2;
    private static final int MUTED = 0xFF8A949E;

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

    SecondScreenPanel(Context context) {
        super(context);
        setOrientation(VERTICAL);
        setBackgroundColor(BG);
        setPadding(dp(22), dp(18), dp(22), dp(16));

        LinearLayout header = new LinearLayout(context);
        header.setOrientation(HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        addView(header, match());

        TextView title = new TextView(context);
        title.setText("HARD CORPS: UPRISING");
        title.setTextSize(13);
        title.setLetterSpacing(0.14f);
        title.setTextColor(ACCENT);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        header.addView(title, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        stateChip = new TextView(context);
        stateChip.setTextSize(12);
        stateChip.setPadding(dp(10), dp(4), dp(10), dp(4));
        header.addView(stateChip);

        metrics = new LinearLayout(context);
        metrics.setOrientation(HORIZONTAL);
        metrics.setGravity(Gravity.CENTER_VERTICAL);
        metrics.setPadding(0, dp(12), 0, dp(12));
        addView(metrics, match());

        fpsValue = new TextView(context);
        fpsValue.setTextSize(46);
        fpsValue.setTextColor(TEXT);
        fpsValue.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        fpsValue.setIncludeFontPadding(false);
        metrics.addView(fpsValue);

        LinearLayout fpsLabels = new LinearLayout(context);
        fpsLabels.setOrientation(VERTICAL);
        fpsLabels.setPadding(dp(8), 0, dp(18), 0);
        metrics.addView(fpsLabels);
        TextView unit = new TextView(context);
        unit.setText("FPS");
        unit.setTextSize(14);
        unit.setTextColor(ACCENT);
        unit.setTypeface(Typeface.DEFAULT_BOLD);
        fpsLabels.addView(unit);
        TextView caption = new TextView(context);
        caption.setText("最近 3 秒帧率");
        caption.setTextSize(10);
        caption.setTextColor(MUTED);
        fpsLabels.addView(caption);

        spark = new Spark(context);
        metrics.addView(spark, new LayoutParams(0, dp(78), 1f));

        grid = new LinearLayout(context);
        grid.setOrientation(VERTICAL);
        grid.setBackground(rounded(CARD, 14));
        grid.setPadding(dp(16), dp(6), dp(16), dp(6));
        addView(grid, match());

        LinearLayout row = new LinearLayout(context);
        row.setOrientation(HORIZONTAL);
        grid.addView(row, wrap());
        gpuValue = addMetric(row, "GPU 时间");
        cpuValue = addMetric(row, "CPU 主线程");
        frameValue = addMetric(row, "整帧");

        LinearLayout row2 = new LinearLayout(context);
        row2.setOrientation(HORIZONTAL);
        grid.addView(row2, wrap());
        loadValue = addMetric(row2, "进程 CPU");
        drawValue = addMetric(row2, "绘制调用");
        resourceValue = addMetric(row2, "纹理 / 管线");

        characters = new CharacterBar(context);
        addView(characters, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));

        LinearLayout footer = new LinearLayout(context);
        footer.setOrientation(HORIZONTAL);
        footer.setGravity(Gravity.CENTER_VERTICAL);
        addView(footer, match());

        TextView hint = new TextView(context);
        hint.setText("Select / Back 打开菜单   ·   Start 开始游戏");
        hint.setTextSize(11);
        hint.setTextColor(MUTED);
        footer.addView(hint, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        layoutValue = new TextView(context);
        layoutValue.setTextSize(11);
        layoutValue.setTextColor(ACCENT);
        footer.addView(layoutValue);
    }

    @Override protected void onMeasure(int width, int height) {
        int available = MeasureSpec.getSize(height);
        grid.setVisibility(available >= dp(490) ? VISIBLE : GONE);
        metrics.setVisibility(available >= dp(320) ? VISIBLE : GONE);
        super.onMeasure(width, height);
    }

    void apply(double[] sample) {
        boolean paused = sample.length > 6 && sample[6] != 0;
        characters.refresh(paused);
        double fps = sample[0];
        stateChip.setText(paused ? "已暂停" : "运行中");
        stateChip.setTextColor(paused ? 0xFF1A1A1A : 0xFF0C1A10);
        stateChip.setBackground(rounded(paused ? 0xFFE8B33A : 0xFF5BD08A, 9));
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
        layoutValue.setText(nintendo ? "按键：任天堂布局" : "按键：微软布局");
    }

    private static String ms(double value) {
        return value < 0 ? "--" : String.format(java.util.Locale.ROOT, "%.2f ms", value);
    }

    private TextView addMetric(LinearLayout row, String label) {
        LinearLayout cell = new LinearLayout(getContext());
        cell.setOrientation(VERTICAL);
        cell.setPadding(0, dp(7), 0, dp(7));
        row.addView(cell, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));
        TextView name = new TextView(getContext());
        name.setText(label);
        name.setTextSize(10);
        name.setTextColor(MUTED);
        cell.addView(name);
        TextView value = new TextView(getContext());
        value.setText("--");
        value.setTextSize(16);
        value.setTextColor(TEXT);
        value.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.NORMAL));
        cell.addView(value);
        return value;
    }

    private static LinearLayout.LayoutParams match() {
        return new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
    }

    private static LinearLayout.LayoutParams wrap() {
        return new LinearLayout.LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
    }

    private GradientDrawable rounded(int color, int radius) {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(color);
        drawable.setCornerRadius(dp(radius));
        return drawable;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    /** Rolling frame-rate trace, newest sample on the right. */
    private final class Spark extends View {
        private final float[] values = new float[72];
        private int count;
        private final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint grid = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();

        Spark(Context context) {
            super(context);
            line.setStyle(Paint.Style.STROKE);
            line.setStrokeWidth(dp(2));
            line.setStrokeJoin(Paint.Join.ROUND);
            line.setColor(ACCENT);
            fill.setStyle(Paint.Style.FILL);
            fill.setColor(0x33FF7A18);
            grid.setStyle(Paint.Style.STROKE);
            grid.setStrokeWidth(dp(1));
            grid.setColor(0x1FFFFFFF);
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
            for (int i = 1; i < 3; ++i) {
                float y = height * i / 3f;
                canvas.drawLine(0, y, width, y, grid);
            }
            if (count < 2) return;
            float peak = 60f;
            for (int i = 0; i < count; ++i) peak = Math.max(peak, values[i]);
            float step = width / (float) (values.length - 1);
            float offset = width - step * (count - 1);
            path.reset();
            for (int i = 0; i < count; ++i) {
                float x = offset + step * i;
                float y = height - Math.min(values[i], peak) / peak * height;
                if (i == 0) path.moveTo(x, y);
                else path.lineTo(x, y);
            }
            canvas.drawPath(path, line);
            path.lineTo(offset + step * (count - 1), height);
            path.lineTo(offset, height);
            path.close();
            canvas.drawPath(path, fill);
        }
    }
}
