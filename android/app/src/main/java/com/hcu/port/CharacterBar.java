// SPDX-License-Identifier: GPL-2.0-only
package com.hcu.port;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * Tactical character & palette deployment bar for the lower screen, styled after
 * Hard Corps: Uprising's emerald/gunmetal military HUD.
 */
final class CharacterBar extends LinearLayout {
    private static final String[] CODES = {"BH", "CL", "HD", "HT", "LV"};
    private static final String[] NAMES = {"巴哈姆特", "克里斯托", "哈利", "小百合", "利维坦"};
    private static final String[] CALLSIGNS = {"BAHAMUT", "KRYSTAL", "HARLEY", "SAYURI", "LEVIATHAN"};
    private static final int[] PORTRAITS = {
            R.drawable.char_bahamut,
            R.drawable.char_krystal,
            R.drawable.char_harley,
            R.drawable.char_sayuri,
            R.drawable.char_leviathan,
    };
    private static final int COLOR_COUNT = 7;

    private static final int GREEN = 0xFF1CE87A;
    private static final int GREEN_BRIGHT = 0xFF8AFFB8;
    private static final int GREEN_DEEP = 0xFF0E6B3A;
    private static final int STEEL_GREEN = 0xFF284236;

    private static native void nativePanel(boolean visible);
    private static native int nativeState(boolean paused);
    private static native int nativeColor();
    private static native int nativeSlot();
    private static native boolean nativeRequest(int from, int to);
    private static native boolean nativeRequestColor(int color);

    private final TextView status;
    private final TextView subHint;
    private final FrameLayout[] cards = new FrameLayout[CODES.length];
    private final ImageView[] portraits = new ImageView[CODES.length];
    private final TextView[] badges = new TextView[CODES.length];
    private final TextView[] nameLabels = new TextView[CODES.length];
    private final TextView[] callsignLabels = new TextView[CODES.length];
    private final LinearLayout[] plates = new LinearLayout[CODES.length];
    private final TextView[] colorButtons = new TextView[COLOR_COUNT];
    private final TextView colorLabel;

    private int lastState = Integer.MIN_VALUE;
    private int lastColor = Integer.MIN_VALUE;
    private int lastSlot = -1;

    CharacterBar(Context context) {
        super(context);
        setOrientation(VERTICAL);
        setPadding(0, dp(3), 0, dp(3));

        // Tactical section header strip
        LinearLayout header = new LinearLayout(context);
        header.setOrientation(HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        header.setPadding(dp(2), dp(2), dp(2), dp(4));
        addView(header, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));

        View accentSlash = new View(context);
        accentSlash.setBackground(new SlantedTagDrawable(GREEN, dp(3)));
        LayoutParams slashParams = new LayoutParams(dp(8), dp(14));
        slashParams.rightMargin = dp(6);
        header.addView(accentSlash, slashParams);

        status = new TextView(context);
        status.setTextColor(0xFFEFF8F2);
        status.setTextSize(12);
        status.setTypeface(Typeface.create(Typeface.DEFAULT, Typeface.BOLD_ITALIC));
        status.setLetterSpacing(0.05f);
        header.addView(status, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        subHint = new TextView(context);
        subHint.setText("点击立绘切换");
        subHint.setTextColor(GREEN_BRIGHT);
        subHint.setTextSize(10);
        subHint.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        subHint.setLetterSpacing(0.08f);
        header.addView(subHint);

        // 5-unit tactical roster row
        LinearLayout row = new LinearLayout(context);
        row.setOrientation(HORIZONTAL);
        addView(row, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));

        for (int i = 0; i < cards.length; i++) {
            final int target = i;
            FrameLayout card = cards[i] = new FrameLayout(context);
            card.setClipChildren(true);
            LayoutParams cardParams = new LayoutParams(0, LayoutParams.MATCH_PARENT, 1f);
            cardParams.setMargins(dp(3), dp(2), dp(3), dp(4));
            row.addView(card, cardParams);
            card.setContentDescription("切换到" + NAMES[i]);
            card.setFocusable(false);

            // Full-body character artwork
            ImageView portrait = portraits[i] = new ImageView(context);
            portrait.setImageResource(PORTRAITS[i]);
            portrait.setScaleType(ImageView.ScaleType.FIT_CENTER);
            portrait.setAdjustViewBounds(false);
            FrameLayout.LayoutParams imgParams = new FrameLayout.LayoutParams(
                    LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT);
            imgParams.setMargins(dp(2), dp(7), dp(2), dp(28));
            card.addView(portrait, imgParams);

            // Top-left unit / 1P / 2P badge
            TextView badge = badges[i] = new TextView(context);
            badge.setTextSize(9);
            badge.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
            badge.setPadding(dp(5), dp(1), dp(6), dp(1));
            FrameLayout.LayoutParams badgeParams = new FrameLayout.LayoutParams(
                    LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT, Gravity.TOP | Gravity.START);
            badgeParams.setMargins(dp(4), dp(4), 0, 0);
            card.addView(badge, badgeParams);

            // Bottom tactical nameplate
            LinearLayout plate = plates[i] = new LinearLayout(context);
            plate.setOrientation(VERTICAL);
            plate.setGravity(Gravity.CENTER);
            plate.setPadding(dp(3), dp(2), dp(3), dp(3));
            FrameLayout.LayoutParams plateParams = new FrameLayout.LayoutParams(
                    LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT, Gravity.BOTTOM);
            plateParams.setMargins(dp(2), 0, dp(2), dp(2));
            card.addView(plate, plateParams);

            TextView name = nameLabels[i] = new TextView(context);
            name.setGravity(Gravity.CENTER);
            name.setTypeface(Typeface.create(Typeface.DEFAULT, Typeface.BOLD_ITALIC));
            name.setTextSize(12);
            name.setSingleLine();
            name.setIncludeFontPadding(false);
            name.setText(NAMES[i]);
            plate.addView(name);

            TextView callsign = callsignLabels[i] = new TextView(context);
            callsign.setGravity(Gravity.CENTER);
            callsign.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
            callsign.setTextSize(8);
            callsign.setLetterSpacing(0.10f);
            callsign.setSingleLine();
            callsign.setIncludeFontPadding(false);
            callsign.setText(CALLSIGNS[i]);
            plate.addView(callsign);

            card.setOnClickListener(v -> {
                if (lastState >= 0 && nativeRequest(lastState, target)) render(-2, lastColor, lastSlot);
            });
        }

        // 7-color palette selector bar
        LinearLayout colorRow = new LinearLayout(context);
        colorRow.setOrientation(HORIZONTAL);
        colorRow.setGravity(Gravity.CENTER_VERTICAL);
        colorRow.setPadding(dp(2), dp(3), dp(2), dp(2));
        addView(colorRow, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));

        colorLabel = new TextView(context);
        colorLabel.setText("配色");
        colorLabel.setTextSize(11);
        colorLabel.setTypeface(Typeface.DEFAULT_BOLD);
        colorLabel.setTextColor(0xFF7CA38E);
        colorLabel.setPadding(0, 0, dp(6), 0);
        colorRow.addView(colorLabel, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));

        for (int c = 0; c < COLOR_COUNT; c++) {
            final int colorIndex = c;
            TextView btn = colorButtons[c] = new TextView(context);
            btn.setText(String.valueOf(c + 1));
            btn.setGravity(Gravity.CENTER);
            btn.setTextSize(11);
            btn.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
            btn.setFocusable(false);
            btn.setContentDescription("切换角色配色 " + (c + 1));
            LayoutParams btnParams = new LayoutParams(0, dp(24), 1f);
            btnParams.setMargins(dp(2), 0, dp(2), 0);
            colorRow.addView(btn, btnParams);
            btn.setOnClickListener(v -> {
                if (lastState >= 0 && nativeRequestColor(colorIndex)) {
                    render(lastState, colorIndex, lastSlot);
                }
            });
        }

        render(-1, -1, 0);
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        nativePanel(true);
    }

    @Override protected void onDetachedFromWindow() {
        nativePanel(false);
        super.onDetachedFromWindow();
    }

    static void cycleNextCharacter() {
        int cur = nativeState(false);
        if (cur >= 0 && cur < NAMES.length) {
            nativeRequest(cur, (cur + 1) % NAMES.length);
        }
    }

    void refresh(boolean paused) {
        render(nativeState(paused), nativeColor(), nativeSlot());
    }

    private void render(int state, int color, int slot) {
        if (state == lastState && color == lastColor && slot == lastSlot) return;
        lastState = state;
        lastColor = color;
        lastSlot = slot;

        String playerTag = slot == 1 ? "2P" : "1P";
        boolean playable = state >= 0;
        status.setText(playable ? playerTag + " 当前角色 · " + NAMES[state]
                : state == -2 ? "正在切换出击角色…"
                : state == -3 ? "角色资源未就绪，请重新进入关卡"
                : state == -5 ? "专属动作中，请稍后换人"
                : state == -4 ? "暂停中，继续游戏后可换人"
                : "进入关卡后可点击立绘换人");
        subHint.setText(playable ? "点击立绘切换" : "待命");
        subHint.setTextColor(playable ? GREEN_BRIGHT : 0xFF6B8576);

        for (int i = 0; i < cards.length; i++) {
            boolean selected = i == state;
            cards[i].setBackground(new TacticalCardDrawable(selected, dp(10), dp(2)));
            cards[i].setSelected(selected);
            cards[i].setEnabled(playable && !selected);
            cards[i].setAlpha(playable ? 1f : 0.62f);

            portraits[i].setAlpha(selected ? 1f : (playable ? 0.90f : 0.78f));
            portraits[i].setScaleX(selected ? 1.05f : 1.0f);
            portraits[i].setScaleY(selected ? 1.05f : 1.0f);

            badges[i].setText(selected ? playerTag : String.format(java.util.Locale.ROOT, "0%d", i + 1));
            badges[i].setTextColor(selected ? 0xFF04140B : 0xFF84A693);
            badges[i].setBackground(new SlantedTagDrawable(
                    selected ? GREEN : 0xCC111D17, dp(4)));

            plates[i].setBackground(new PlateDrawable(selected, dp(6)));
            nameLabels[i].setTextColor(selected ? 0xFFFFFFFF : 0xFFD2E3D9);
            callsignLabels[i].setTextColor(selected ? GREEN_BRIGHT : 0xFF6E8E7D);
        }

        colorLabel.setTextColor(playable ? GREEN_BRIGHT : 0xFF5A7566);
        for (int c = 0; c < COLOR_COUNT; c++) {
            boolean activeCol = playable && c == color;
            TextView btn = colorButtons[c];
            btn.setEnabled(playable && !activeCol);
            btn.setAlpha(playable ? 1f : 0.45f);
            btn.setTextColor(activeCol ? 0xFF04140B : (playable ? 0xFFD2E3D9 : 0xFF6E8E7D));
            btn.setBackground(new ColorChipDrawable(activeCol, dp(5), dp(1)));
        }
    }

    private int dp(int n) { return Math.round(n * getResources().getDisplayMetrics().density); }

    /** Chamfered gunmetal/emerald card frame with visor-green glow and targeting brackets. */
    private static final class TacticalCardDrawable extends Drawable {
        private final boolean selected;
        private final float cut;
        private final float stroke;
        private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint glowPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint stripePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint borderPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint bracketPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path clipPath = new Path();

        TacticalCardDrawable(boolean selected, float cut, float stroke) {
            this.selected = selected;
            this.cut = cut;
            this.stroke = stroke;
            stripePaint.setStyle(Paint.Style.STROKE);
            stripePaint.setStrokeWidth(stroke * 1.4f);
            stripePaint.setColor(selected ? 0x2628F088 : 0x0FFFFFFF);
            borderPaint.setStyle(Paint.Style.STROKE);
            borderPaint.setStrokeWidth(selected ? stroke : stroke * 0.65f);
            borderPaint.setColor(selected ? GREEN : STEEL_GREEN);
            bracketPaint.setStyle(Paint.Style.STROKE);
            bracketPaint.setStrokeWidth(stroke * 1.1f);
            bracketPaint.setColor(selected ? GREEN_BRIGHT : 0xFF476E5B);
        }

        @Override protected void onBoundsChange(Rect b) {
            super.onBoundsChange(b);
            float w = b.width();
            float h = b.height();
            if (w <= 0 || h <= 0) return;

            clipPath.reset();
            clipPath.moveTo(b.left, b.top);
            clipPath.lineTo(b.right - cut, b.top);
            clipPath.lineTo(b.right, b.top + cut);
            clipPath.lineTo(b.right, b.bottom);
            clipPath.lineTo(b.left + cut, b.bottom);
            clipPath.lineTo(b.left, b.bottom - cut);
            clipPath.close();

            if (selected) {
                fillPaint.setShader(new LinearGradient(
                        0, b.top, 0, b.bottom,
                        new int[]{0xFF0F4428, 0xFF082215, 0xFF05100B},
                        new float[]{0f, 0.55f, 1f}, Shader.TileMode.CLAMP));
                glowPaint.setShader(new RadialGradient(
                        b.exactCenterX(), b.top + h * 0.42f, Math.max(w, h) * 0.62f,
                        0x661CE87A, 0x001CE87A, Shader.TileMode.CLAMP));
            } else {
                fillPaint.setShader(new LinearGradient(
                        0, b.top, 0, b.bottom,
                        new int[]{0xFF13201A, 0xFF0C1511, 0xFF080E0B},
                        new float[]{0f, 0.5f, 1f}, Shader.TileMode.CLAMP));
                glowPaint.setShader(null);
            }
        }

        @Override public void draw(Canvas canvas) {
            Rect b = getBounds();
            if (b.isEmpty()) return;

            canvas.save();
            canvas.clipPath(clipPath);
            canvas.drawPath(clipPath, fillPaint);
            if (selected) {
                canvas.drawRect(b, glowPaint);
            }
            float step = cut * 1.4f;
            for (float x = -b.height(); x < b.width() + b.height(); x += step) {
                canvas.drawLine(b.left + x, b.bottom, b.left + x + b.height() * 0.65f, b.top, stripePaint);
            }
            canvas.restore();

            canvas.drawPath(clipPath, borderPaint);

            float tick = cut * 0.9f;
            float inset = stroke * 0.6f;
            canvas.drawLine(b.left + inset, b.top + inset, b.left + tick, b.top + inset, bracketPaint);
            canvas.drawLine(b.left + inset, b.top + inset, b.left + inset, b.top + tick, bracketPaint);
            if (selected) {
                canvas.drawLine(b.right - tick, b.bottom - inset, b.right - inset, b.bottom - inset, bracketPaint);
                canvas.drawLine(b.right - inset, b.bottom - tick, b.right - inset, b.bottom - inset, bracketPaint);
            }
        }

        @Override public void setAlpha(int alpha) {
            fillPaint.setAlpha(alpha);
            borderPaint.setAlpha(alpha);
        }
        @Override public void setColorFilter(ColorFilter cf) { fillPaint.setColorFilter(cf); }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** Bottom nameplate bar with an angled emerald/steel accent top edge. */
    private static final class PlateDrawable extends Drawable {
        private final float cut;
        private final Paint bg = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();

        PlateDrawable(boolean selected, float cut) {
            this.cut = cut;
            bg.setColor(selected ? 0xE60D5932 : 0xD90A130F);
            line.setColor(selected ? GREEN_BRIGHT : 0xFF315243);
            line.setStrokeWidth(selected ? 3f : 2f);
        }

        @Override protected void onBoundsChange(Rect b) {
            super.onBoundsChange(b);
            path.reset();
            path.moveTo(b.left, b.top);
            path.lineTo(b.right, b.top);
            path.lineTo(b.right, b.bottom);
            path.lineTo(b.left + cut, b.bottom);
            path.lineTo(b.left, b.bottom - cut);
            path.close();
        }

        @Override public void draw(Canvas canvas) {
            Rect b = getBounds();
            if (b.isEmpty()) return;
            canvas.drawPath(path, bg);
            canvas.drawLine(b.left, b.top, b.right, b.top, line);
        }

        @Override public void setAlpha(int alpha) { bg.setAlpha(alpha); }
        @Override public void setColorFilter(ColorFilter cf) { bg.setColorFilter(cf); }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** Chamfered color palette selector button. */
    private static final class ColorChipDrawable extends Drawable {
        private final float cut;
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint border = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();

        ColorChipDrawable(boolean selected, float cut, float stroke) {
            this.cut = cut;
            fill.setColor(selected ? GREEN : 0xFF0F1A15);
            border.setStyle(Paint.Style.STROKE);
            border.setStrokeWidth(selected ? stroke * 1.5f : stroke);
            border.setColor(selected ? GREEN_BRIGHT : STEEL_GREEN);
        }

        @Override protected void onBoundsChange(Rect b) {
            super.onBoundsChange(b);
            float c = Math.min(cut, Math.min(b.width(), b.height()) * 0.4f);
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

    /** Small parallelogram tactical badge. */
    private static final class SlantedTagDrawable extends Drawable {
        private final float slant;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();

        SlantedTagDrawable(int color, float slant) {
            this.slant = slant;
            paint.setColor(color);
        }

        @Override protected void onBoundsChange(Rect b) {
            super.onBoundsChange(b);
            path.reset();
            path.moveTo(b.left + slant, b.top);
            path.lineTo(b.right, b.top);
            path.lineTo(b.right - slant, b.bottom);
            path.lineTo(b.left, b.bottom);
            path.close();
        }

        @Override public void draw(Canvas canvas) {
            if (!getBounds().isEmpty()) canvas.drawPath(path, paint);
        }

        @Override public void setAlpha(int alpha) { paint.setAlpha(alpha); }
        @Override public void setColorFilter(ColorFilter cf) { paint.setColorFilter(cf); }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }
}
