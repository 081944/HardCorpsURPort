package com.hcu.port;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.KeyEvent;
import android.view.WindowManager;
import android.view.View;
import android.widget.RelativeLayout;
import android.widget.TextView;
import android.graphics.Color;
import android.graphics.Typeface;
import org.libsdl.app.SDLActivity;

public class MainActivity extends SDLActivity {
    private static native void nativeStopLan();
    public static native long nativeGetPresentCount();
    public static native String nativeGetPerformance();
    private TextView performancePanel;
    private final Runnable samplePerformance = new Runnable() {
        @Override public void run() {
            if (performancePanel != null) performancePanel.setText(nativeGetPerformance());
            diagnostics.postDelayed(this, 250);
        }
    };
    private final Handler diagnostics = new Handler(Looper.getMainLooper());
    private final Runnable samplePresentation = new Runnable() {
        @Override public void run() {
            Log.i("HcuDiagnostics", "Vulkan presents=" + nativeGetPresentCount());
            diagnostics.postDelayed(this, 5000);
        }
    };
    public static native void nativeSetDriverConfig(String directory, String name, String hooks,
                                                     boolean turnip, boolean turbo);
    @Override protected String[] getLibraries() { return new String[]{"c++_shared", "rexruntimerd", "hcu"}; }
    @Override protected String getMainSharedObject() { return getApplicationInfo().nativeLibraryDir + "/libhcu.so"; }
    @Override protected String getMainFunction() { return "SDL_main"; }
    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        nativeSetDriverConfig(getIntent().getStringExtra("driverDirectory"), "vulkan.ad07xx.so",
                getApplicationInfo().nativeLibraryDir, getIntent().getBooleanExtra("turnip", false), true);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        diagnostics.postDelayed(samplePresentation, 5000);
        // Android view overlay: updating the labels does not request extra
        // Vulkan game presents or attach an always-redrawing ImGui dialog.
        performancePanel = new TextView(this);
        performancePanel.setTextColor(Color.WHITE);
        performancePanel.setBackgroundColor(0xB8000000);
        performancePanel.setTextSize(13);
        performancePanel.setTypeface(Typeface.MONOSPACE);
        int pad = Math.round(8 * getResources().getDisplayMetrics().density);
        performancePanel.setPadding(pad, pad, pad, pad);
        performancePanel.setFocusable(false);
        performancePanel.setClickable(false);
        performancePanel.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        RelativeLayout.LayoutParams panelLayout = new RelativeLayout.LayoutParams(
                RelativeLayout.LayoutParams.WRAP_CONTENT, RelativeLayout.LayoutParams.WRAP_CONTENT);
        panelLayout.addRule(RelativeLayout.ALIGN_PARENT_TOP);
        panelLayout.addRule(RelativeLayout.ALIGN_PARENT_RIGHT);
        panelLayout.setMargins(pad, pad, pad, pad);
        mLayout.addView(performancePanel, panelLayout);
    }
    @Override protected void onResume() {
        super.onResume();
        diagnostics.removeCallbacks(samplePerformance);
        diagnostics.post(samplePerformance);
    }
    @Override protected void onPause() {
        diagnostics.removeCallbacks(samplePerformance);
        super.onPause();
    }
    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        if (KeyEvent.isGamepadButton(event.getKeyCode())) {
            Log.i("HcuInput", "key=" + event.getKeyCode() + " action=" + event.getAction()
                    + " device=" + event.getDeviceId() + " source=" + event.getSource());
        }
        return super.dispatchKeyEvent(event);
    }
    @Override protected void onDestroy() {
        diagnostics.removeCallbacks(samplePresentation);
        diagnostics.removeCallbacks(samplePerformance);
        nativeStopLan();
        super.onDestroy();
    }
}
