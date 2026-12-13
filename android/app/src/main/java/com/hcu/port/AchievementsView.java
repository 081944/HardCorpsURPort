package com.hcu.port;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.ColorMatrix;
import android.graphics.ColorMatrixColorFilter;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.HashMap;
import java.util.Map;

/**
 * Full-screen Android overlay listing Hard Corps: Uprising's 12 achievements
 * with original XDBF icons, gamerscore summary, and gamepad navigation.
 */
final class AchievementsView extends FrameLayout {
    interface Listener {
        void onCloseAchievements();
    }

    private static native String[] nativeListAchievements();
    static native byte[] nativeGetIcon(int imageId);

    private static final int PANEL_BG = 0xF50B1410;
    private static final int GREEN = 0xFF1CE87A;
    private static final int GREEN_BRIGHT = 0xFF8AFFB8;
    private static final int ROW_LOCKED = 0xFF101B16;
    private static final int ROW_UNLOCKED = 0xFF123020;
    private static final int BORDER = 0xFF284638;
    private static final int TEXT = 0xFFEFF8F2;
    private static final int MUTED = 0xFF7B9C8A;

    private final Listener listener;
    private final TextView summaryText;
    private final View progressFill;
    private final ScrollView scroll;
    private final LinearLayout listContainer;
    private final Map<Integer, Bitmap> iconCache = new HashMap<>();
    private final ColorMatrixColorFilter lockedFilter;
    private boolean open;

    AchievementsView(Context context, Listener listener) {
        super(context);
        this.listener = listener;
        setBackgroundColor(0xD8000000);
        setVisibility(GONE);

        ColorMatrix cm = new ColorMatrix();
        cm.setSaturation(0.15f);
        lockedFilter = new ColorMatrixColorFilter(cm);

        LinearLayout panel = new LinearLayout(context);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setBackground(box(PANEL_BG, BORDER, dp(10), dp(1)));
        panel.setPadding(dp(20), dp(14), dp(20), dp(12));

        LayoutParams panelParams = new LayoutParams(dp(540), dp(370), Gravity.CENTER);
        addView(panel, panelParams);

        // Header row
        LinearLayout header = new LinearLayout(context);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        panel.addView(header, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));

        TextView title = new TextView(context);
        title.setText("成就 // ACHIEVEMENTS");
        title.setTextSize(18);
        title.setTypeface(Typeface.create(Typeface.DEFAULT, Typeface.BOLD_ITALIC));
        title.setTextColor(TEXT);
        header.addView(title, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        TextView closeBtn = new TextView(context);
        closeBtn.setText("✕ 关闭");
        closeBtn.setTextSize(12);
        closeBtn.setTypeface(Typeface.DEFAULT_BOLD);
        closeBtn.setTextColor(GREEN_BRIGHT);
        closeBtn.setPadding(dp(10), dp(4), dp(10), dp(4));
        closeBtn.setBackground(box(0xFF10241A, GREEN, dp(6), dp(1)));
        closeBtn.setOnClickListener(v -> listener.onCloseAchievements());
        header.addView(closeBtn);

        // Summary + progress bar
        summaryText = new TextView(context);
        summaryText.setTextSize(12);
        summaryText.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        summaryText.setTextColor(GREEN_BRIGHT);
        summaryText.setPadding(0, dp(6), 0, dp(4));
        panel.addView(summaryText);

        FrameLayout track = new FrameLayout(context);
        track.setBackgroundColor(0xFF172920);
        LinearLayout.LayoutParams trackParams = new LinearLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, dp(5));
        trackParams.bottomMargin = dp(10);
        panel.addView(track, trackParams);

        progressFill = new View(context);
        progressFill.setBackgroundColor(GREEN);
        track.addView(progressFill, new FrameLayout.LayoutParams(0, LayoutParams.MATCH_PARENT));

        // Scrollable achievement rows
        scroll = new ScrollView(context);
        scroll.setVerticalScrollBarEnabled(true);
        LinearLayout.LayoutParams scrollParams = new LinearLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, 0, 1f);
        panel.addView(scroll, scrollParams);

        listContainer = new LinearLayout(context);
        listContainer.setOrientation(LinearLayout.VERTICAL);
        scroll.addView(listContainer, new ScrollView.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));

        // Footer hint
        TextView hint = new TextView(context);
        hint.setText("十字键 / L1 R1 滚动列表   ·   B / 返回 关闭");
        hint.setTextSize(11);
        hint.setTextColor(MUTED);
        hint.setPadding(0, dp(8), 0, 0);
        panel.addView(hint);
    }

    boolean isOpen() { return open; }

    void show() {
        reload();
        open = true;
        setVisibility(VISIBLE);
        scroll.scrollTo(0, 0);
        setAlpha(0f);
        animate().alpha(1f).setDuration(120).start();
    }

    void hide() {
        open = false;
        setVisibility(GONE);
    }

    boolean handleKey(KeyEvent event) {
        if (event.getAction() != KeyEvent.ACTION_DOWN) return true;
        switch (event.getKeyCode()) {
            case KeyEvent.KEYCODE_DPAD_UP:
            case KeyEvent.KEYCODE_BUTTON_L1:
                scroll.smoothScrollBy(0, -dp(76));
                return true;
            case KeyEvent.KEYCODE_DPAD_DOWN:
            case KeyEvent.KEYCODE_BUTTON_R1:
                scroll.smoothScrollBy(0, dp(76));
                return true;
            case KeyEvent.KEYCODE_BUTTON_B:
            case KeyEvent.KEYCODE_BUTTON_SELECT:
            case KeyEvent.KEYCODE_BACK:
                if (event.getRepeatCount() == 0) listener.onCloseAchievements();
                return true;
            default:
                return true;
        }
    }

    private void reload() {
        listContainer.removeAllViews();
        String[] entries = nativeListAchievements();
        int total = entries == null ? 0 : entries.length;
        int unlockedCount = 0;
        int earnedScore = 0;
        int totalScore = 0;

        if (entries != null) {
            for (String raw : entries) {
                String[] parts = raw.split("\t", -1);
                if (parts.length < 6) continue;
                String label = parts[1];
                String desc = parts[2];
                int score = parseInt(parts[3], 0);
                boolean unlocked = "1".equals(parts[4]);
                int imageId = parseInt(parts[5], 0);

                totalScore += score;
                if (unlocked) {
                    unlockedCount++;
                    earnedScore += score;
                }
                listContainer.addView(buildRow(label, desc, score, unlocked, imageId));
            }
        }

        if (total == 0) {
            TextView empty = new TextView(getContext());
            empty.setText("暂未读取到成就数据");
            empty.setTextColor(MUTED);
            empty.setTextSize(13);
            empty.setPadding(dp(8), dp(20), dp(8), dp(20));
            listContainer.addView(empty);
        }

        summaryText.setText(String.format(java.util.Locale.ROOT,
                "已解锁 %d / %d    ·    成就点 %dG / %dG    (进度自动保存)",
                unlockedCount, total, earnedScore, totalScore));
        final float ratio = total > 0 ? (float) unlockedCount / total : 0f;
        progressFill.post(() -> {
            View parent = (View) progressFill.getParent();
            if (parent == null) return;
            LayoutParams lp = (LayoutParams) progressFill.getLayoutParams();
            lp.width = Math.round(parent.getWidth() * ratio);
            progressFill.setLayoutParams(lp);
        });
    }

    private View buildRow(String label, String desc, int score, boolean unlocked, int imageId) {
        LinearLayout row = new LinearLayout(getContext());
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(10), dp(8), dp(12), dp(8));
        row.setBackground(box(unlocked ? ROW_UNLOCKED : ROW_LOCKED,
                unlocked ? GREEN : BORDER, dp(8), dp(1)));
        LinearLayout.LayoutParams rowParams = new LinearLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        rowParams.bottomMargin = dp(6);
        row.setLayoutParams(rowParams);

        ImageView icon = new ImageView(getContext());
        Bitmap bmp = loadIcon(imageId);
        if (bmp != null) {
            icon.setImageBitmap(bmp);
            if (!unlocked) {
                icon.setColorFilter(lockedFilter);
                icon.setAlpha(0.50f);
            }
        } else {
            icon.setBackgroundColor(unlocked ? 0xFF184A2F : 0xFF1A2620);
        }
        LinearLayout.LayoutParams iconParams = new LinearLayout.LayoutParams(dp(42), dp(42));
        iconParams.rightMargin = dp(12);
        row.addView(icon, iconParams);

        LinearLayout texts = new LinearLayout(getContext());
        texts.setOrientation(LinearLayout.VERTICAL);
        row.addView(texts, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        LinearLayout topLine = new LinearLayout(getContext());
        topLine.setOrientation(LinearLayout.HORIZONTAL);
        topLine.setGravity(Gravity.CENTER_VERTICAL);
        texts.addView(topLine);

        TextView title = new TextView(getContext());
        title.setText(label);
        title.setTextSize(14);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setTextColor(unlocked ? Color.WHITE : 0xFFB8C9BF);
        topLine.addView(title, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        TextView badge = new TextView(getContext());
        badge.setText((unlocked ? "✓ " : "") + score + "G");
        badge.setTextSize(11);
        badge.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        badge.setTextColor(unlocked ? 0xFF04140B : MUTED);
        badge.setPadding(dp(7), dp(2), dp(7), dp(2));
        badge.setBackground(box(unlocked ? GREEN : 0xFF18241E,
                unlocked ? GREEN_BRIGHT : BORDER, dp(5), dp(1)));
        topLine.addView(badge);

        TextView note = new TextView(getContext());
        note.setText(desc);
        note.setTextSize(11);
        note.setTextColor(unlocked ? 0xFFCDE6D7 : MUTED);
        note.setPadding(0, dp(3), 0, 0);
        texts.addView(note);

        return row;
    }

    private Bitmap loadIcon(int imageId) {
        if (imageId == 0) return null;
        if (iconCache.containsKey(imageId)) return iconCache.get(imageId);
        byte[] data = nativeGetIcon(imageId);
        Bitmap bmp = (data != null && data.length > 0)
                ? BitmapFactory.decodeByteArray(data, 0, data.length) : null;
        iconCache.put(imageId, bmp);
        return bmp;
    }

    private static int parseInt(String s, int fallback) {
        try { return Integer.parseInt(s); } catch (Exception e) { return fallback; }
    }

    private GradientDrawable box(int fill, int stroke, int radius, int strokeWidth) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(fill);
        d.setCornerRadius(radius);
        d.setStroke(strokeWidth, stroke);
        return d;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
