// SPDX-License-Identifier: GPL-2.0-only
package com.hcu.port;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;

final class CharacterBar extends LinearLayout {
    private static final String[] CODES = {"BH", "CL", "HD", "HT", "LV"};
    private static final String[] NAMES = {"巴哈姆特", "克莉丝", "哈雷", "小百合", "利维坦"};
    private static native void nativePanel(boolean visible);
    private static native int nativeState(boolean paused);
    private static native boolean nativeRequest(int from, int to);

    private final TextView status;
    private final LinearLayout[] cards = new LinearLayout[CODES.length];
    private int last = Integer.MIN_VALUE;

    CharacterBar(Context context) {
        super(context);
        setOrientation(VERTICAL);
        status = new TextView(context);
        status.setTextColor(0xffedeff2);
        status.setTextSize(13);
        status.setGravity(Gravity.CENTER);
        addView(status, new LayoutParams(-1, dp(32)));
        LinearLayout row = new LinearLayout(context);
        addView(row, new LayoutParams(-1, 0, 1));
        ImageView[] portraits = new ImageView[CODES.length];
        for (int i = 0; i < cards.length; i++) {
            int target = i;
            LinearLayout card = cards[i] = new LinearLayout(context);
            card.setOrientation(VERTICAL);
            card.setPadding(dp(3), dp(4), dp(3), dp(4));
            LayoutParams params = new LayoutParams(0, -1, 1);
            params.setMargins(dp(2), 0, dp(2), dp(6));
            row.addView(card, params);
            card.setContentDescription("切换到" + NAMES[i]);
            card.addView(portraits[i] = new ImageView(context), new LayoutParams(-1, 0, 1));
            TextView label = new TextView(context);
            label.setGravity(Gravity.CENTER);
            label.setTypeface(Typeface.DEFAULT_BOLD);
            label.setTextSize(12);
            label.setSingleLine();
            label.setTextColor(0xffffffff);
            label.setText(NAMES[i]);
            card.addView(label, new LayoutParams(-1, dp(22)));
            card.setOnClickListener(v -> {
                if (last >= 0 && nativeRequest(last, target)) render(-2);
            });
            card.setFocusable(false);
        }
        render(-1);
        new Thread(() -> {
            for (int i = 0; i < portraits.length; i++) {
                ImageView view = portraits[i];
                try {
                    Bitmap icon = readPortrait(CODES[i]);
                    view.post(() -> view.setImageBitmap(icon));
                } catch (IOException | SecurityException unavailable) {
                    // The name remains a usable touch target without the portrait.
                }
            }
        }, "HCU portraits").start();
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        nativePanel(true);
    }

    @Override protected void onDetachedFromWindow() {
        nativePanel(false);
        super.onDetachedFromWindow();
    }

    void refresh(boolean paused) { render(nativeState(paused)); }

    private void render(int state) {
        if (state == last) return;
        last = state;
        status.setText(state >= 0 ? "1P  ·  " + NAMES[state] + "    点击头像换人"
                : state == -2 ? "正在切换角色…"
                : state == -3 ? "角色资源未就绪，请重新进入关卡"
                : state == -6 ? "局域网联机期间无法换人"
                : state == -5 ? "专属动作中，请稍后换人"
                : state == -4 ? "暂停中，继续游戏后可换人"
                : "进入单人关卡后可换人");
        for (int i = 0; i < cards.length; i++) {
            boolean selected = i == state;
            GradientDrawable bg = new GradientDrawable();
            bg.setCornerRadius(dp(9));
            bg.setColor(selected ? 0xff603413 : 0xff263039);
            if (selected) bg.setStroke(dp(2), 0xffff8a32);
            cards[i].setBackground(bg);
            cards[i].setSelected(selected);
            cards[i].setEnabled(state >= 0 && !selected);
            cards[i].setAlpha(state >= 0 ? 1f : .55f);
        }
    }

    private int dp(int n) { return Math.round(n * getResources().getDisplayMetrics().density); }

    // The title's selection portraits use 8-bit Xenos tiles with 14 tiles per row.
    private static Bitmap readPortrait(String code) throws IOException {
        File file = new File(GamePaths.GAME, "DataXENON/Gui/Img/chara_" + code + "_00.bin");
        try (DataInputStream in = new DataInputStream(new FileInputStream(file))) {
            if (in.readInt() != 432 || in.readInt() != 328 || in.readInt() != 1024
                    || in.readInt() != 159744 || in.readInt() != 7) throw new IOException();
            in.readFully(new byte[12]);
            int[] palette = new int[256];
            for (int i = 0; i < 256; i++) palette[i] = in.readInt();
            palette[0] = 0;
            byte[] tiles = new byte[159744];
            in.readFully(tiles);
            int[] pixels = new int[432 * 328];
            for (int y = 0; y < 328; y++) {
                for (int x = 0; x < 432; x++) {
                    int macro = ((x >> 5) + (y >> 5) * 14) << 7;
                    int micro = (x & 7) + ((y & 14) << 2);
                    int o = macro + ((micro & ~15) << 1) + (micro & 15) + ((y & 1) << 4);
                    int offset = ((o & ~511) << 3) + ((y & 16) << 7) + ((o & 448) << 2)
                            + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (o & 63);
                    pixels[y * 432 + x] = palette[tiles[offset] & 255];
                }
            }
            return Bitmap.createBitmap(pixels, 432, 328, Bitmap.Config.ARGB_8888);
        }
    }
}
