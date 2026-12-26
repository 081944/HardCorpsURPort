package com.hcu.port;

import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.drawable.GradientDrawable;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.os.SystemClock;
import android.os.VibrationAttributes;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.VibratorManager;
import android.util.Log;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.View;
import android.view.WindowManager;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.RelativeLayout;
import android.widget.TextView;
import android.graphics.Color;
import android.graphics.Typeface;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import org.libsdl.app.SDLActivity;

public class MainActivity extends SDLActivity {
    private static native void nativeStopLan();
    public static native long nativeGetPresentCount();
    public static native String nativeGetPerformance();
    public static native double[] nativeGetStats();
    public static native void nativeSetPaused(boolean paused);
    private static native void nativeSetBackgroundPaused(boolean paused);
    private static native void nativeSetSurface(Surface surface);
    private static native void nativeSetExiting();
    private static native long nativeWaitVibrationEvent(int timeoutMs);
    private static native void nativeWakeVibration();
    private static native boolean nativeConsumeOpenAchievements();
    private static native String nativePopAchievementToast();
    public static native void nativeSetDriverConfig(String directory, String name, String hooks,
                                                     boolean turnip, boolean turbo);

    private static final String PREFS = "hcu";
    private static final String KEY_FPS = "fps_overlay";
    private static final String KEY_NINTENDO = "nintendo_abxy";
    private static final String KEY_VIBRATION = "vibration_enabled";
    private static final String KEY_SECOND_SCREEN = "second_screen";
    private static final String KEY_USE_TURNIP = "use_turnip";
    private static final String TURNIP_ASSET_DIR = "turnip-27-r4";
    private static final String TURNIP_LIB_NAME = "libvulkan_freedreno.so";

    private SharedPreferences prefs;
    private boolean fpsVisible;
    private boolean nintendoAbxy;
    private volatile boolean vibrationEnabled;
    private boolean secondScreenEnabled;
    private Vibrator vibrator;
    private boolean hasPrimitives;
    private volatile boolean vibrationThreadRunning;
    private Thread vibrationThread;
    private volatile boolean continuousVibActive;
    private TextView performancePanel;
    private PauseMenuView pauseMenu;
    private AchievementsView achievementsView;
    private LinearLayout achievementBanner;
    private ImageView achievementBannerIcon;
    private TextView achievementBannerText;
    private SecondScreen secondScreen;
    private AudioManager audioManager;
    private AudioFocusRequest audioFocusRequest;
    private final Runnable hideAchievementBanner = new Runnable() {
        @Override public void run() {
            if (achievementBanner != null) achievementBanner.setVisibility(View.GONE);
        }
    };
    private final Runnable pollAchievements = new Runnable() {
        @Override public void run() {
            if (nativeConsumeOpenAchievements()) openAchievements();
            String toast = nativePopAchievementToast();
            if (toast != null) showAchievementBanner(toast);
            diagnostics.postDelayed(this, 150);
        }
    };
    private final Handler diagnostics = new Handler(Looper.getMainLooper());
    private final Runnable samplePerformance = new Runnable() {
        @Override public void run() {
            if (fpsVisible && performancePanel != null) performancePanel.setText(nativeGetPerformance());
            diagnostics.postDelayed(this, 250);
        }
    };
    private final Runnable samplePresentation = new Runnable() {
        @Override public void run() {
            Log.i("HcuDiagnostics", "Vulkan presents=" + nativeGetPresentCount());
            diagnostics.postDelayed(this, 5000);
        }
    };
    private final Runnable sampleSecondScreen = new Runnable() {
        @Override public void run() {
            if (secondScreen != null) secondScreen.update(nativeGetStats());
            diagnostics.postDelayed(this, 250);
        }
    };
    private final PauseMenuView.Listener menuListener = new PauseMenuView.Listener() {
        @Override public void onResumeGame() {
            resumeGame();
        }
        @Override public void onQuitGame() {
            quitGame();
        }
        @Override public void onFpsOverlayChanged(boolean visible) {
            fpsVisible = visible;
            prefs.edit().putBoolean(KEY_FPS, visible).apply();
            if (performancePanel != null) {
                performancePanel.setVisibility(visible ? View.VISIBLE : View.GONE);
            }
        }
        @Override public void onAbxySwapChanged(boolean nintendo) {
            nintendoAbxy = nintendo;
            prefs.edit().putBoolean(KEY_NINTENDO, nintendo).apply();
            if (secondScreen != null) secondScreen.setInputLayout(nintendo);
        }
        @Override public void onVibrationChanged(boolean enabled) {
            vibrationEnabled = enabled;
            prefs.edit().putBoolean(KEY_VIBRATION, enabled).apply();
            if (!enabled) stopVibration();
        }
        @Override public void onSecondScreenChanged(boolean enabled) {
            secondScreenEnabled = enabled;
            prefs.edit().putBoolean(KEY_SECOND_SCREEN, enabled).apply();
            if (secondScreen == null) return;
            if (enabled) {
                secondScreen.startWatching(diagnostics, () -> {
                    diagnostics.removeCallbacks(sampleSecondScreen);
                    diagnostics.post(sampleSecondScreen);
                });
            } else {
                diagnostics.removeCallbacks(sampleSecondScreen);
                secondScreen.stopWatching();
            }
        }
    };

    @Override protected String[] getLibraries() { return new String[]{"c++_shared", "rexruntimerd", "hcu"}; }
    @Override protected String getMainSharedObject() { return getApplicationInfo().nativeLibraryDir + "/libhcu.so"; }
    @Override protected String getMainFunction() { return "SDL_main"; }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        prefs = getSharedPreferences(PREFS, MODE_PRIVATE);
        configureVulkanDriver(prefs.getBoolean(KEY_USE_TURNIP, true));
        if (mSurface != null) {
            SurfaceHolder holder = mSurface.getHolder();
            holder.addCallback(new SurfaceHolder.Callback() {
                @Override public void surfaceCreated(SurfaceHolder h) {
                    nativeSetSurface(h.getSurface());
                }
                @Override public void surfaceChanged(SurfaceHolder h, int format, int width, int height) {
                    nativeSetSurface(h.getSurface());
                }
                @Override public void surfaceDestroyed(SurfaceHolder h) {
                    nativeSetSurface(null);
                }
            });
            Surface initial = holder.getSurface();
            if (initial != null && initial.isValid()) nativeSetSurface(initial);
        }
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        fpsVisible = prefs.getBoolean(KEY_FPS, true);
        nintendoAbxy = prefs.getBoolean(KEY_NINTENDO, false);
        vibrationEnabled = prefs.getBoolean(KEY_VIBRATION, true);
        secondScreenEnabled = prefs.getBoolean(KEY_SECOND_SCREEN, true);
        initVibrator();
        createPerformancePanel();
        createAchievementBanner();
        pauseMenu = new PauseMenuView(this, menuListener, fpsVisible, nintendoAbxy,
                vibrationEnabled, secondScreenEnabled);
        mLayout.addView(pauseMenu, new RelativeLayout.LayoutParams(
                RelativeLayout.LayoutParams.MATCH_PARENT, RelativeLayout.LayoutParams.MATCH_PARENT));
        achievementsView = new AchievementsView(this, this::closeAchievements);
        mLayout.addView(achievementsView, new RelativeLayout.LayoutParams(
                RelativeLayout.LayoutParams.MATCH_PARENT, RelativeLayout.LayoutParams.MATCH_PARENT));
        secondScreen = new SecondScreen(this);
        secondScreen.setInputLayout(nintendoAbxy);
        requestGameAudioFocus();
        diagnostics.postDelayed(samplePresentation, 5000);
    }

    private void configureVulkanDriver(boolean useTurnip) {
        String hooksDir = getApplicationInfo().nativeLibraryDir;
        if (!useTurnip) {
            nativeSetDriverConfig(null, null, hooksDir, false, true);
            return;
        }
        try {
            File driverDir = new File(getFilesDir(), "drivers/" + TURNIP_ASSET_DIR);
            if (!driverDir.exists() && !driverDir.mkdirs()) {
                throw new IllegalStateException("Cannot create driver dir: " + driverDir);
            }
            File outLib = new File(driverDir, TURNIP_LIB_NAME);
            String assetPath = TURNIP_ASSET_DIR + "/" + TURNIP_LIB_NAME;
            long expectedSize = -1;
            try (android.content.res.AssetFileDescriptor afd = getAssets().openFd(assetPath)) {
                expectedSize = afd.getLength();
            } catch (Exception ignored) {
                // Compressed asset: fall back to extracting if missing.
            }
            if (!outLib.exists() || (expectedSize > 0 && outLib.length() != expectedSize)) {
                File tmp = new File(driverDir, TURNIP_LIB_NAME + ".tmp");
                try (InputStream in = getAssets().open(assetPath);
                     FileOutputStream out = new FileOutputStream(tmp)) {
                    byte[] buf = new byte[65536];
                    int n;
                    while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
                }
                if (outLib.exists() && !outLib.delete()) {
                    throw new IllegalStateException("Cannot replace old driver: " + outLib);
                }
                if (!tmp.renameTo(outLib)) {
                    throw new IllegalStateException("Cannot move extracted driver into place: " + outLib);
                }
            }
            nativeSetDriverConfig(driverDir.getAbsolutePath(), TURNIP_LIB_NAME, hooksDir, true, true);
            Log.i("HcuDriver", "Configured Turnip driver: " + outLib.getAbsolutePath());
        } catch (Exception e) {
            Log.e("HcuDriver", "Failed to extract Turnip driver; falling back to system Vulkan", e);
            nativeSetDriverConfig(null, null, hooksDir, false, true);
        }
    }

    private void createPerformancePanel() {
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
        performancePanel.setVisibility(fpsVisible ? View.VISIBLE : View.GONE);
        RelativeLayout.LayoutParams panelLayout = new RelativeLayout.LayoutParams(
                RelativeLayout.LayoutParams.WRAP_CONTENT, RelativeLayout.LayoutParams.WRAP_CONTENT);
        panelLayout.addRule(RelativeLayout.ALIGN_PARENT_TOP);
        panelLayout.addRule(RelativeLayout.ALIGN_PARENT_RIGHT);
        panelLayout.setMargins(pad, pad, pad, pad);
        mLayout.addView(performancePanel, panelLayout);
    }

    private void createAchievementBanner() {
        float d = getResources().getDisplayMetrics().density;
        int pad = Math.round(10 * d);
        achievementBanner = new LinearLayout(this);
        achievementBanner.setOrientation(LinearLayout.HORIZONTAL);
        achievementBanner.setGravity(Gravity.CENTER_VERTICAL);
        achievementBanner.setPadding(pad, Math.round(8 * d), Math.round(14 * d), Math.round(8 * d));
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(0xEE0B1C13);
        bg.setCornerRadius(Math.round(8 * d));
        bg.setStroke(Math.round(1.5f * d), 0xFF1CE87A);
        achievementBanner.setBackground(bg);
        achievementBanner.setVisibility(View.GONE);
        achievementBanner.setFocusable(false);
        achievementBanner.setClickable(false);

        achievementBannerIcon = new ImageView(this);
        int iconSize = Math.round(34 * d);
        LinearLayout.LayoutParams iconLp = new LinearLayout.LayoutParams(iconSize, iconSize);
        iconLp.rightMargin = pad;
        achievementBanner.addView(achievementBannerIcon, iconLp);

        achievementBannerText = new TextView(this);
        achievementBannerText.setTextColor(Color.WHITE);
        achievementBannerText.setTextSize(13);
        achievementBannerText.setTypeface(Typeface.DEFAULT_BOLD);
        achievementBanner.addView(achievementBannerText);

        RelativeLayout.LayoutParams lp = new RelativeLayout.LayoutParams(
                RelativeLayout.LayoutParams.WRAP_CONTENT, RelativeLayout.LayoutParams.WRAP_CONTENT);
        lp.addRule(RelativeLayout.ALIGN_PARENT_TOP);
        lp.addRule(RelativeLayout.CENTER_HORIZONTAL);
        lp.topMargin = Math.round(14 * d);
        mLayout.addView(achievementBanner, lp);
    }

    private void showAchievementBanner(String packed) {
        if (achievementBanner == null) return;
        String[] parts = packed.split("\t", -1);
        String label = parts.length > 0 ? parts[0] : "";
        String score = parts.length > 1 ? parts[1] : "0";
        int imageId = 0;
        if (parts.length > 2) {
            try { imageId = Integer.parseInt(parts[2]); } catch (Exception ignored) {}
        }
        byte[] iconBytes = imageId != 0 ? AchievementsView.nativeGetIcon(imageId) : null;
        if (iconBytes != null && iconBytes.length > 0) {
            Bitmap bmp = BitmapFactory.decodeByteArray(iconBytes, 0, iconBytes.length);
            achievementBannerIcon.setImageBitmap(bmp);
            achievementBannerIcon.setVisibility(View.VISIBLE);
        } else {
            achievementBannerIcon.setVisibility(View.GONE);
        }
        achievementBannerText.setText("成就解锁 · " + label + " (" + score + "G)");
        achievementBanner.setVisibility(View.VISIBLE);
        achievementBanner.setAlpha(0f);
        achievementBanner.animate().alpha(1f).setDuration(180).start();
        diagnostics.removeCallbacks(hideAchievementBanner);
        diagnostics.postDelayed(hideAchievementBanner, 4000);
    }

    private void openAchievements() {
        if (achievementsView == null || achievementsView.isOpen()) return;
        if (pauseMenu != null && pauseMenu.isOpen()) return;
        nativeSetPaused(true);
        achievementsView.show();
    }

    private void closeAchievements() {
        if (achievementsView == null || !achievementsView.isOpen()) return;
        achievementsView.hide();
        nativeSetPaused(false);
    }

    private void requestGameAudioFocus() {
        if (audioManager == null) {
            audioManager = (AudioManager) getSystemService(AUDIO_SERVICE);
        }
        if (audioManager == null) return;
        if (audioFocusRequest == null) {
            AudioAttributes attrs = new AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_GAME)
                    .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
                    .build();
            audioFocusRequest = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                    .setAudioAttributes(attrs)
                    .setAcceptsDelayedFocusGain(false)
                    .setOnAudioFocusChangeListener(focusChange -> {})
                    .build();
        }
        audioManager.requestAudioFocus(audioFocusRequest);
    }

    private void abandonGameAudioFocus() {
        if (audioManager != null && audioFocusRequest != null) {
            audioManager.abandonAudioFocusRequest(audioFocusRequest);
        }
    }

    private void initVibrator() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            VibratorManager vm = (VibratorManager) getSystemService(VIBRATOR_MANAGER_SERVICE);
            if (vm != null) vibrator = vm.getDefaultVibrator();
        } else {
            vibrator = (Vibrator) getSystemService(VIBRATOR_SERVICE);
        }
        if (vibrator != null && Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            hasPrimitives = vibrator.areAllPrimitivesSupported(
                    VibrationEffect.Composition.PRIMITIVE_CLICK,
                    VibrationEffect.Composition.PRIMITIVE_THUD);
        }
    }

    private void vibrateEffect(VibrationEffect effect) {
        if (vibrator == null || effect == null) return;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            VibrationAttributes attrs = new VibrationAttributes.Builder()
                    .setUsage(VibrationAttributes.USAGE_MEDIA)
                    .build();
            vibrator.vibrate(effect, attrs);
        } else {
            vibrator.vibrate(effect);
        }
    }

    private void fireOneShot(long durationMs, int amp) {
        if (vibrator == null) return;
        int effectAmp = vibrator.hasAmplitudeControl() ? amp : VibrationEffect.DEFAULT_AMPLITUDE;
        vibrateEffect(VibrationEffect.createOneShot(durationMs, effectAmp));
    }

    private void firePrimitive(int primType, int scale255) {
        if (vibrator == null) return;
        float scale = Math.max(0.1f, Math.min(1.0f, scale255 / 255.0f));
        if (hasPrimitives && Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            VibrationEffect.Composition comp = VibrationEffect.startComposition();
            if (primType == 1) {
                comp.addPrimitive(VibrationEffect.Composition.PRIMITIVE_CLICK, scale);
            } else if (primType == 2) {
                comp.addPrimitive(VibrationEffect.Composition.PRIMITIVE_THUD, scale);
            } else {
                // Sword hit enemy: instant double-thud punch (zero ramp-up lag, strong tactile hit).
                comp.addPrimitive(VibrationEffect.Composition.PRIMITIVE_THUD, 1.0f);
                comp.addPrimitive(VibrationEffect.Composition.PRIMITIVE_THUD, 0.75f, 0);
            }
            vibrateEffect(comp.compose());
        } else {
            if (primType == 1) fireOneShot(22, 110);
            else if (primType == 2) fireOneShot(28, 145);
            else fireOneShot(36, 195);
        }
    }

    private void startVibrationThread() {
        if (vibrator == null || !vibrator.hasVibrator()) return;
        if (vibrationThread != null && vibrationThread.isAlive()) return;
        vibrationThreadRunning = true;
        vibrationThread = new Thread(() -> {
            Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_AUDIO);
            while (vibrationThreadRunning) {
                long ev = nativeWaitVibrationEvent(250);
                if (!vibrationThreadRunning || ev == 0) continue;
                boolean overlayOpen = (pauseMenu != null && pauseMenu.isOpen())
                        || (achievementsView != null && achievementsView.isOpen());
                if (!vibrationEnabled || overlayOpen) {
                    if (continuousVibActive) {
                        vibrator.cancel();
                        continuousVibActive = false;
                    }
                    continue;
                }
                int kind = (int) (ev >>> 48);
                if (kind == 1) {
                    int durationMs = (int) ((ev >>> 8) & 0xFFFFL);
                    int amp = (int) (ev & 0xFFL);
                    if (durationMs > 0 && amp > 0) {
                        fireOneShot(durationMs, amp);
                    }
                } else if (kind == 3) {
                    int primType = (int) ((ev >>> 8) & 0xFFFFL);
                    int scale255 = (int) (ev & 0xFFL);
                    if (primType > 0 && scale255 > 0) {
                        firePrimitive(primType, scale255);
                    }
                } else if (kind == 2) {
                    int packed = (int) (ev & 0xFFFFFFFFL);
                    int left = (packed >>> 16) & 0xFFFF;
                    int right = packed & 0xFFFF;
                    int raw = Math.min(65535, Math.max(left, right) + Math.min(left, right) / 4);
                    if (raw >= 1024) {
                        int amp = Math.max(140, Math.min(255, (raw * 255) / 45000));
                        fireOneShot(150, amp);
                        continuousVibActive = true;
                    } else if (continuousVibActive) {
                        vibrator.cancel();
                        continuousVibActive = false;
                    }
                }
            }
        }, "hcu-vib");
        vibrationThread.setDaemon(true);
        vibrationThread.start();
    }

    private void stopVibrationThread() {
        vibrationThreadRunning = false;
        nativeWakeVibration();
        stopVibration();
        vibrationThread = null;
    }

    private void stopVibration() {
        if (vibrator != null) {
            vibrator.cancel();
        }
        continuousVibActive = false;
    }

    private void pauseGame() {
        if (pauseMenu == null || pauseMenu.isOpen()) return;
        stopVibration();
        nativeSetPaused(true);
        pauseMenu.show();
    }

    private void resumeGame() {
        if (pauseMenu == null || !pauseMenu.isOpen()) return;
        pauseMenu.hide();
        nativeSetPaused(false);
    }

    private void quitGame() {
        pauseMenu.hide();
        nativeSetPaused(false);
        finishAndRemoveTask();
        // The guest can still be unwinding its last frame; make sure the
        // process really goes away if the runtime does not exit on its own.
        diagnostics.postDelayed(() -> Process.killProcess(Process.myPid()), 2000);
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        if (achievementsView != null && achievementsView.isOpen()) return achievementsView.handleKey(event);
        if (pauseMenu != null && pauseMenu.isOpen()) return pauseMenu.handleKey(event);
        final int keyCode = event.getKeyCode();
        if (keyCode == KeyEvent.KEYCODE_BUTTON_SELECT) {
            if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0) {
                CharacterBar.cycleNextCharacter();
            }
            return true;
        }
        if (event.getAction() == KeyEvent.ACTION_DOWN && isPauseKey(keyCode)) {
            pauseGame();
            return true;
        }
        int mapped = nintendoAbxy ? swappedKey(keyCode) : keyCode;
        if (KeyEvent.isGamepadButton(keyCode)) {
            Log.i("HcuInput", "key=" + mapped + " (raw=" + keyCode + ") action=" + event.getAction()
                    + " device=" + event.getDeviceId() + " source=" + event.getSource());
        }
        if (mapped == keyCode) return super.dispatchKeyEvent(event);
        return super.dispatchKeyEvent(new KeyEvent(event.getDownTime(), event.getEventTime(),
                event.getAction(), mapped, event.getRepeatCount(), event.getMetaState(),
                event.getDeviceId(), event.getScanCode(), event.getFlags(), event.getSource()));
    }

    /** Back or Menu opens the pause menu; Select cycles characters; Start stays with the game. */
    private static boolean isPauseKey(int keyCode) {
        return keyCode == KeyEvent.KEYCODE_BACK
                || keyCode == KeyEvent.KEYCODE_MENU;
    }

    private static int swappedKey(int keyCode) {
        switch (keyCode) {
            case KeyEvent.KEYCODE_BUTTON_A: return KeyEvent.KEYCODE_BUTTON_B;
            case KeyEvent.KEYCODE_BUTTON_B: return KeyEvent.KEYCODE_BUTTON_A;
            case KeyEvent.KEYCODE_BUTTON_X: return KeyEvent.KEYCODE_BUTTON_Y;
            case KeyEvent.KEYCODE_BUTTON_Y: return KeyEvent.KEYCODE_BUTTON_X;
            default: return keyCode;
        }
    }

    @Override protected void onResume() {
        super.onResume();
        requestGameAudioFocus();
        nativeSetBackgroundPaused(false);
        diagnostics.removeCallbacks(samplePerformance);
        diagnostics.post(samplePerformance);
        diagnostics.removeCallbacks(pollAchievements);
        diagnostics.post(pollAchievements);
        startVibrationThread();
        if (secondScreen != null && secondScreenEnabled) {
            secondScreen.startWatching(diagnostics, () -> {
                diagnostics.removeCallbacks(sampleSecondScreen);
                diagnostics.post(sampleSecondScreen);
            });
        }
    }

    @Override protected void onPause() {
        stopVibrationThread();
        abandonGameAudioFocus();
        nativeSetBackgroundPaused(true);
        diagnostics.removeCallbacks(samplePerformance);
        diagnostics.removeCallbacks(pollAchievements);
        diagnostics.removeCallbacks(sampleSecondScreen);
        if (secondScreen != null) secondScreen.stopWatching();
        super.onPause();
    }

    @Override protected void onDestroy() {
        stopVibrationThread();
        abandonGameAudioFocus();
        nativeSetExiting();
        nativeSetBackgroundPaused(false);
        diagnostics.removeCallbacks(samplePresentation);
        diagnostics.removeCallbacks(samplePerformance);
        diagnostics.removeCallbacks(pollAchievements);
        diagnostics.removeCallbacks(hideAchievementBanner);
        diagnostics.removeCallbacks(sampleSecondScreen);
        if (secondScreen != null) secondScreen.stopWatching();
        nativeStopLan();
        super.onDestroy();
    }
}
