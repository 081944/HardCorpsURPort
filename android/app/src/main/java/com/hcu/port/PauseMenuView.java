package com.hcu.port;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;

/**
 * Full-screen pause menu drawn over the SDL surface. The game itself is frozen
 * by the native backend, so this view only has to move focus and report the
 * option changes back to {@link MainActivity}.
 */
final class PauseMenuView extends FrameLayout {
    interface Listener {
        void onResumeGame();
        void onQuitGame();
        void onFpsOverlayChanged(boolean visible);
        void onAbxySwapChanged(boolean nintendo);
        void onSecondScreenChanged(boolean enabled);
    }

    interface ToggleHandler {
        void onChanged(boolean value);
    }

    private static final int PANEL_COLOR = 0xF2161A1C;
    private static final int ROW_COLOR = 0x1AFFFFFF;
    private static final int ROW_SELECTED_COLOR = 0x2EFF7A18;
    private static final int ACCENT = 0xFFFF7A18;
    private static final int SECONDARY = 0xB3FFFFFF;

    private final Listener listener;
    private final List<View> rows = new ArrayList<>();
    private final List<Runnable> activations = new ArrayList<>();
    private static native void nativeSetPowerSaving(boolean enabled);
    private static final String POWER_SAVING = "render_power_saving";
    private static native void nativeSetSpriteSmoothing(boolean enabled);
    private static final String SMOOTH_SPRITES = "smooth_sprites";
    private final RenderResolution resolution;
    private final int resolutionRow;
    private int selected;
    private boolean open;
    private boolean quitArmed;
    private TextView quitLabel;

    PauseMenuView(Context context, Listener listener, boolean fpsVisible, boolean nintendo,
                  boolean secondScreen) {
        super(context);
        this.listener = listener;
        setBackgroundColor(0xCC000000);
        setVisibility(GONE);

        int pad = dp(26);
        LinearLayout panel = new LinearLayout(context);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setBackground(panelBackground());
        panel.setPadding(pad, dp(16), pad, dp(18));
        ScrollView scroll = new ScrollView(context);
        scroll.addView(panel, new ScrollView.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        addView(scroll, new LayoutParams(dp(430), LayoutParams.WRAP_CONTENT, Gravity.CENTER));

        TextView title = new TextView(context);
        title.setText("暂停");
        title.setTextSize(26);
        title.setTextColor(Color.WHITE);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        panel.addView(title);

        TextView subtitle = new TextView(context);
        subtitle.setText("Hard Corps: Uprising");
        subtitle.setTextSize(12);
        subtitle.setTextColor(ACCENT);
        subtitle.setPadding(0, 0, 0, dp(12));
        panel.addView(subtitle);

        addToggle(panel, "显示帧数", "FPS、GPU、CPU 与整帧时间", fpsVisible,
                listener::onFpsOverlayChanged);
        resolution = new RenderResolution(context);
        resolutionRow = rows.size();
        LinearLayout sizeRow = createRow(panel, "场景分辨率", "左右切换，继续游戏后生效");
        sizeRow.addView(resolution);
        register(sizeRow, () -> resolution.step(1));
        SharedPreferences prefs = context.getSharedPreferences("hcu", Context.MODE_PRIVATE);
        boolean powerSaving = prefs.getBoolean(POWER_SAVING, true);
        nativeSetPowerSaving(powerSaving);
        addToggle(panel, "节能渲染", "合并场景绘制，降低泛光开销，保留场景分辨率", powerSaving, enabled -> {
            nativeSetPowerSaving(enabled);
            prefs.edit().putBoolean(POWER_SAVING, enabled).apply();
        });
        boolean smoothing = prefs.getBoolean(SMOOTH_SPRITES, true);
        nativeSetSpriteSmoothing(smoothing);
        addToggle(panel, "角色与界面平滑", "柔化像素边缘，关闭可恢复原画", smoothing, enabled -> {
            nativeSetSpriteSmoothing(enabled);
            prefs.edit().putBoolean(SMOOTH_SPRITES, enabled).apply();
        });
        addToggle(panel, "ABXY 布局", "开启后 A↔B、X↔Y 互换（任天堂布局）", nintendo,
                listener::onAbxySwapChanged);
        addToggle(panel, "第二屏状态面板", "在拓展屏显示帧率曲线与运行状态", secondScreen,
                listener::onSecondScreenChanged);
        addAction(panel, "继续游戏", listener::onResumeGame);
        quitLabel = addAction(panel, "退出游戏", this::requestQuit);

        TextView hint = new TextView(context);
        hint.setText("十字键选择 · A 确认 · B 返回游戏");
        hint.setTextSize(11);
        hint.setTextColor(SECONDARY);
        hint.setPadding(0, dp(10), 0, 0);
        panel.addView(hint);
    }

    boolean isOpen() {
        return open;
    }

    void show() {
        open = true;
        quitArmed = false;
        quitLabel.setText("退出游戏");
        setVisibility(VISIBLE);
        select(0, false);
        setAlpha(0f);
        animate().alpha(1f).setDuration(120).start();
    }

    void hide() {
        open = false;
        setVisibility(GONE);
    }

    /** Consumes every key while the menu is up so the game receives nothing. */
    boolean handleKey(KeyEvent event) {
        if (event.getAction() != KeyEvent.ACTION_DOWN) return true;
        switch (event.getKeyCode()) {
            case KeyEvent.KEYCODE_DPAD_LEFT:
            case KeyEvent.KEYCODE_DPAD_RIGHT:
                if (event.getRepeatCount() == 0) {
                    int step = event.getKeyCode() == KeyEvent.KEYCODE_DPAD_LEFT ? -1 : 1;
                    if (selected == resolutionRow) resolution.step(step);
                    else select(step, true);
                }
                return true;
            case KeyEvent.KEYCODE_DPAD_UP:
            case KeyEvent.KEYCODE_BUTTON_L1:
                if (event.getRepeatCount() == 0) select(-1, true);
                return true;
            case KeyEvent.KEYCODE_DPAD_DOWN:
            case KeyEvent.KEYCODE_BUTTON_R1:
                if (event.getRepeatCount() == 0) select(1, true);
                return true;
            case KeyEvent.KEYCODE_BUTTON_A:
            case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_DPAD_CENTER:
            case KeyEvent.KEYCODE_SPACE:
                if (event.getRepeatCount() == 0) activations.get(selected).run();
                return true;
            case KeyEvent.KEYCODE_BUTTON_B:
            case KeyEvent.KEYCODE_BUTTON_SELECT:
            case KeyEvent.KEYCODE_BACK:
                listener.onResumeGame();
                return true;
            default:
                return true;
        }
    }

    private void select(int delta, boolean fromKey) {
        int count = rows.size();
        if (fromKey) selected = Math.floorMod(selected + delta, count);
        for (int i = 0; i < count; ++i) {
            View row = rows.get(i);
            boolean chosen = i == selected;
            row.setBackground(rowBackground(chosen));
            if (chosen && fromKey) row.requestFocus();
        }
    }

    private void addToggle(LinearLayout panel, String label, String detail, boolean checked,
                           ToggleHandler handler) {
        LinearLayout row = createRow(panel, label, detail);
        Switch toggle = new Switch(getContext());
        toggle.setChecked(checked);
        toggle.setClickable(false);
        toggle.setFocusable(false);
        row.addView(toggle);
        register(row, () -> {
            toggle.setChecked(!toggle.isChecked());
            handler.onChanged(toggle.isChecked());
        });
    }

    private TextView addAction(LinearLayout panel, String label, Runnable action) {
        LinearLayout row = createRow(panel, label, null);
        TextView text = (TextView) ((LinearLayout) row.getChildAt(0)).getChildAt(0);
        register(row, action);
        return text;
    }

    private LinearLayout createRow(LinearLayout panel, String label, String detail) {
        LinearLayout row = new LinearLayout(getContext());
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setBackground(rowBackground(false));
        row.setPadding(dp(16), dp(7), dp(14), dp(7));
        row.setFocusable(true);
        LinearLayout.LayoutParams layout = new LinearLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        layout.bottomMargin = dp(6);
        panel.addView(row, layout);

        LinearLayout texts = new LinearLayout(getContext());
        texts.setOrientation(LinearLayout.VERTICAL);
        row.addView(texts, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));
        TextView title = new TextView(getContext());
        title.setText(label);
        title.setTextSize(16);
        title.setTextColor(Color.WHITE);
        texts.addView(title);
        if (detail != null) {
            TextView note = new TextView(getContext());
            note.setText(detail);
            note.setTextSize(11);
            note.setTextColor(SECONDARY);
            texts.addView(note);
        }
        return row;
    }

    private void register(LinearLayout row, Runnable action) {
        rows.add(row);
        activations.add(action);
        int position = rows.size() - 1;
        row.setOnClickListener(v -> {
            selected = position;
            select(0, false);
            action.run();
        });
    }

    private void requestQuit() {
        if (!quitArmed) {
            quitArmed = true;
            quitLabel.setText("再按一次退出");
            return;
        }
        listener.onQuitGame();
    }

    private GradientDrawable panelBackground() {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(PANEL_COLOR);
        drawable.setCornerRadius(dp(24));
        drawable.setStroke(dp(1), 0x33FFFFFF);
        return drawable;
    }

    private GradientDrawable rowBackground(boolean chosen) {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(chosen ? ROW_SELECTED_COLOR : ROW_COLOR);
        drawable.setCornerRadius(dp(14));
        if (chosen) drawable.setStroke(dp(2), ACCENT);
        return drawable;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
