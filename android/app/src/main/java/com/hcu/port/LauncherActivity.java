package com.hcu.port;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;

import java.io.File;
import java.io.FileInputStream;
import java.io.InputStream;
import java.security.MessageDigest;
import java.util.Locale;

/**
 * Headless gate in front of {@link MainActivity}: it shows no UI of its own and
 * hands over to the SDL activity as soon as the game data is in place. Dialogs
 * are reserved for the two blocking cases - missing all-files access and a
 * missing or mismatched {@code game/default.xex}.
 */
public class LauncherActivity extends Activity {
    private boolean checking;
    private boolean launched;
    private AlertDialog dialog;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().setBackgroundDrawable(new ColorDrawable(Color.BLACK));
    }

    @Override protected void onResume() {
        super.onResume();
        if (!launched && !checking) startOrExplain();
    }

    private void startOrExplain() {
        if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
            askForStorage();
            return;
        }
        checking = true;
        new Thread(() -> {
            String problem = null;
            try {
                GamePaths.prepare();
                File xex = new File(GamePaths.GAME, "default.xex");
                if (!xex.isFile()) {
                    problem = "未找到游戏文件：\n" + xex.getAbsolutePath()
                            + "\n\n请将解包后的 game 目录放到\n" + GamePaths.ROOT + " 下。";
                } else if (!GamePaths.XEX_SHA256.equalsIgnoreCase(sha256(xex))) {
                    problem = "default.xex 校验失败（版本不匹配）：\n" + xex.getAbsolutePath();
                }
            } catch (Exception error) {
                problem = "读取游戏数据失败：" + error.getMessage();
            }
            final String failure = problem;
            runOnUiThread(() -> {
                if (failure == null) {
                    launched = true;
                    startActivity(new Intent(this, MainActivity.class));
                    finish();
                } else {
                    checking = false;
                    showMessage("无法启动", failure);
                }
            });
        }, "hcu-data-check").start();
    }

    private void askForStorage() {
        if (dialog != null && dialog.isShowing()) return;
        dialog = new AlertDialog.Builder(this)
                .setTitle("需要“所有文件访问”权限")
                .setMessage("游戏数据位于 " + GamePaths.ROOT + "，授权后返回即可自动进入游戏。")
                .setCancelable(false)
                .setPositiveButton("去授权", (d, w) -> {
                    if (Build.VERSION.SDK_INT >= 30) {
                        startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                                Uri.parse("package:" + getPackageName())));
                    } else {
                        requestPermissions(new String[]{"android.permission.READ_EXTERNAL_STORAGE",
                                "android.permission.WRITE_EXTERNAL_STORAGE"}, 1);
                    }
                })
                .setNegativeButton("退出", (d, w) -> finish())
                .show();
    }

    private void showMessage(String title, String text) {
        if (dialog != null && dialog.isShowing()) dialog.dismiss();
        dialog = new AlertDialog.Builder(this)
                .setTitle(title)
                .setMessage(text)
                .setPositiveButton("重试", (d, w) -> startOrExplain())
                .setNegativeButton("退出", (d, w) -> finish())
                .show();
    }

    private static String sha256(File file) throws Exception {
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        try (InputStream input = new FileInputStream(file)) {
            byte[] buffer = new byte[65536];
            int count;
            while ((count = input.read(buffer)) != -1) digest.update(buffer, 0, count);
        }
        StringBuilder hash = new StringBuilder();
        for (byte value : digest.digest()) hash.append(String.format(Locale.ROOT, "%02x", value & 255));
        return hash.toString();
    }
}
