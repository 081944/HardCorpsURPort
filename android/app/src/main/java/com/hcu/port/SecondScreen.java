package com.hcu.port;

import android.app.Presentation;
import android.content.Context;
import android.graphics.drawable.ColorDrawable;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.os.Handler;
import android.util.Log;
import android.view.Display;

/**
 * Owns the second-screen presentation. The Thor exposes "Screen-2" as a
 * separate presentation-capable display, so any port panel can live there
 * without touching the game's own window.
 */
final class SecondScreen {
    private static final String TAG = "HcuSecondScreen";

    private final Context context;
    private Panel panel;
    private int displayId = -1;
    private boolean nintendoLayout;
    private boolean wanted;
    private Handler listenerHandler;
    private Runnable onShownCallback;
    private DisplayManager.DisplayListener displayListener;

    SecondScreen(Context context) {
        this.context = context;
    }

    private static Display findDisplay(Context context) {
        DisplayManager manager = (DisplayManager) context.getSystemService(Context.DISPLAY_SERVICE);
        if (manager == null) return null;
        for (Display display : manager.getDisplays()) {
            if (display.getDisplayId() == Display.DEFAULT_DISPLAY) continue;
            if ((display.getFlags() & Display.FLAG_PRESENTATION) == 0) continue;
            if (!display.isValid() || display.getState() == Display.STATE_OFF) continue;
            return display;
        }
        return null;
    }

    boolean show() {
        if (panel != null && panel.isShowing()) return true;
        if (panel != null) dismiss();
        Display display = findDisplay(context);
        if (display == null) {
            Log.i(TAG, "no presentation display available");
            return false;
        }
        try {
            Panel candidate = new Panel(context, display);
            candidate.setInputLayout(nintendoLayout);
            candidate.show();
            panel = candidate;
            displayId = display.getDisplayId();
            Log.i(TAG, "panel shown on display " + displayId + " '" + display.getName() + "' "
                    + display.getMode().getPhysicalWidth() + "x" + display.getMode().getPhysicalHeight());
            return true;
        } catch (Exception error) {
            Log.w(TAG, "presentation failed: " + error);
            panel = null;
            return false;
        }
    }

    private void tryShowAndNotify() {
        if (!wanted) return;
        if (show() && onShownCallback != null) onShownCallback.run();
    }

    void startWatching(Handler handler, Runnable onShown) {
        wanted = true;
        listenerHandler = handler;
        onShownCallback = onShown;
        DisplayManager manager = (DisplayManager) context.getSystemService(Context.DISPLAY_SERVICE);
        if (manager != null && displayListener == null) {
            displayListener = new DisplayManager.DisplayListener() {
                @Override public void onDisplayAdded(int id) { tryShowAndNotify(); }
                @Override public void onDisplayChanged(int id) { tryShowAndNotify(); }
                @Override public void onDisplayRemoved(int id) {
                    if (id == displayId) dismiss();
                }
            };
            manager.registerDisplayListener(displayListener, handler);
        }
        if (show()) {
            if (onShown != null) onShown.run();
        } else if (handler != null) {
            // Secondary display on Thor wakes ~200 ms after onResume; retry if no callback fires.
            handler.postDelayed(this::tryShowAndNotify, 300);
            handler.postDelayed(this::tryShowAndNotify, 800);
        }
    }

    void stopWatching() {
        wanted = false;
        onShownCallback = null;
        if (displayListener != null) {
            DisplayManager manager = (DisplayManager) context.getSystemService(Context.DISPLAY_SERVICE);
            if (manager != null) manager.unregisterDisplayListener(displayListener);
            displayListener = null;
        }
        listenerHandler = null;
        dismiss();
    }

    void dismiss() {
        if (panel == null) return;
        try {
            panel.dismiss();
        } catch (Exception error) {
            Log.w(TAG, "dismiss failed: " + error);
        }
        panel = null;
        displayId = -1;
    }

    void update(double[] stats) {
        if (panel == null || stats == null || stats.length < 10) return;
        panel.apply(stats);
    }

    void setInputLayout(boolean nintendo) {
        nintendoLayout = nintendo;
        if (panel != null) panel.setInputLayout(nintendo);
    }

    boolean isShowing() {
        return panel != null && panel.isShowing();
    }

    private static final class Panel extends Presentation {
        private final SecondScreenPanel content;

        Panel(Context context, Display display) {
            super(context, display);
            content = new SecondScreenPanel(context);
        }

        @Override protected void onCreate(Bundle state) {
            super.onCreate(state);
            getWindow().setBackgroundDrawable(new ColorDrawable(0xFF050907));
            // Keep gamepad focus on the game's display: the panel only displays
            // data, and tapping this screen must not reroute controller input.
            getWindow().addFlags(android.view.WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            setContentView(content);
        }

        @Override public void onDisplayRemoved() {
            Log.i(TAG, "display removed");
            dismiss();
        }

        void apply(double[] stats) {
            content.apply(stats);
        }

        void setInputLayout(boolean nintendo) {
            content.setInputLayout(nintendo);
        }
    }
}
