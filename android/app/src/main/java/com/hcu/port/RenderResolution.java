package com.hcu.port;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Typeface;
import android.view.Gravity;
import android.widget.TextView;

/** Scene resolution, independent of the Android window and the guest video mode. */
final class RenderResolution extends TextView {
    private static final int[] HEIGHTS = {0, 720, 900, 1080};
    private static final String KEY = "scene_height";
    private static native void nativeSetHeight(int height);

    private final SharedPreferences prefs;
    private int index;

    RenderResolution(Context context) {
        super(context);
        prefs = context.getSharedPreferences("hcu", Context.MODE_PRIVATE);
        int saved = prefs.getInt(KEY, 0);
        for (int i = 0; i < HEIGHTS.length; ++i) {
            if (HEIGHTS[i] == saved) index = i;
        }
        setGravity(Gravity.CENTER);
        setTextSize(15);
        setTextColor(0xFFFF9B52);
        setTypeface(Typeface.DEFAULT_BOLD);
        setMinEms(6);
        applySelection();
    }

    void step(int direction) {
        index = Math.floorMod(index + direction, HEIGHTS.length);
        applySelection();
        prefs.edit().putInt(KEY, HEIGHTS[index]).apply();
    }

    private void applySelection() {
        int height = HEIGHTS[index];
        String label = height == 0 ? "原有" : height + "p";
        setText("‹  " + label + "  ›");
        setContentDescription("场景分辨率 " + label);
        nativeSetHeight(height);
    }
}
