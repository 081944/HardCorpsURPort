package com.hcu.port;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.Switch;
import android.widget.TextView;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.util.Locale;

public class LauncherActivity extends Activity {
    private TextView status;
    private Button start;
    private Switch turnip;
    private boolean checking;
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setGravity(Gravity.CENTER);
        panel.setPadding(32, 20, 32, 20);
        TextView title = new TextView(this);
        title.setText("Hard Corps: Uprising · Android 开发版");
        title.setTextSize(25);
        panel.addView(title);
        status = new TextView(this);
        status.setTextSize(16);
        panel.addView(status);
        Button permission = new Button(this);
        permission.setText("授权访问机身 Games 文件夹");
        permission.setOnClickListener(v -> {
            if (Build.VERSION.SDK_INT >= 30) {
                startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())));
            } else {
                requestPermissions(new String[]{"android.permission.READ_EXTERNAL_STORAGE", "android.permission.WRITE_EXTERNAL_STORAGE"}, 1);
            }
        });
        panel.addView(permission);
        turnip = new Switch(this);
        turnip.setText("使用内置 Turnip（Adreno 7xx）");
        // System Vulkan is the validated baseline on Thor. The bundled Turnip
        // currently presents black game frames on this title.
        turnip.setChecked(false);
        panel.addView(turnip);
        start = new Button(this);
        start.setText("校验并启动游戏");
        start.setOnClickListener(v -> validateAndStart());
        panel.addView(start);
        setContentView(panel);
    }
    @Override protected void onResume() {
        super.onResume();
        status.setText("数据：" + GamePaths.ROOT + "\nROM：game/ · 存档：user_data/ · 配置：hcu.toml · 日志：logs/");
    }
    private void validateAndStart() {
        if (checking) return;
        if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
            showError("请先授权访问 Games 文件夹。"); return;
        }
        checking = true;
        start.setEnabled(false);
        final boolean useTurnip = turnip.isChecked();
        new Thread(() -> {
            try {
                GamePaths.prepare();
                File xex = new File(GamePaths.GAME, "default.xex");
                MessageDigest digest = MessageDigest.getInstance("SHA-256");
                try (InputStream input = new FileInputStream(xex)) {
                    byte[] buffer = new byte[65536];
                    int count;
                    while ((count = input.read(buffer)) != -1) digest.update(buffer, 0, count);
                }
                StringBuilder hash = new StringBuilder();
                for (byte value : digest.digest()) hash.append(String.format(Locale.ROOT, "%02x", value & 255));
                if (!hash.toString().equals(GamePaths.XEX_SHA256)) throw new IOException("default.xex 版本不匹配，请使用已校验的本体。");
                File driverDirectory = new File(getFilesDir(), "drivers/turnip-26-r8");
                if (useTurnip) {
                    if (!driverDirectory.isDirectory() && !driverDirectory.mkdirs()) throw new IOException("无法准备驱动目录");
                    File driver = new File(driverDirectory, "vulkan.ad07xx.so");
                    if (!driver.isFile() || driver.length() != 17159433L) {
                        try (InputStream input = getAssets().open("turnip-26-r8/vulkan.ad07xx.so");
                             OutputStream output = Files.newOutputStream(driver.toPath())) {
                            byte[] buffer = new byte[65536];
                            int count;
                            while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
                        }
                    }
                }
                Intent intent = new Intent(this, MainActivity.class);
                intent.putExtra("turnip", useTurnip);
                intent.putExtra("driverDirectory", driverDirectory.getAbsolutePath());
                runOnUiThread(() -> startActivity(intent));
            } catch (Exception error) {
                runOnUiThread(() -> showError(error.getMessage()));
            } finally {
                runOnUiThread(() -> { checking = false; start.setEnabled(true); });
            }
        }, "hcu-data-check").start();
    }
    private void showError(String text) {
        new AlertDialog.Builder(this).setTitle("启动检查").setMessage(text).setPositiveButton("确定", null).show();
    }
}
