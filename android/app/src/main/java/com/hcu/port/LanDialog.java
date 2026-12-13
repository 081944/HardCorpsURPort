// SPDX-License-Identifier: GPL-2.0-only
package com.hcu.port;

import android.app.AlertDialog;
import android.content.Context;
import android.text.InputType;
import android.view.View;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.Toast;

import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.NetworkInterface;
import java.net.SocketException;
import java.security.SecureRandom;
import java.util.Collections;

final class LanDialog {
    private static native boolean start(int address, int code);
    static native void stop();
    private static native String status();

    private static String localAddresses() {
        StringBuilder result = new StringBuilder();
        try {
            for (NetworkInterface nic : Collections.list(NetworkInterface.getNetworkInterfaces())) {
                if (!nic.isUp() || nic.isLoopback()) continue;
                for (InetAddress ip : Collections.list(nic.getInetAddresses())) {
                    if (ip instanceof Inet4Address && ip.isSiteLocalAddress()) {
                        if (result.length() > 0) result.append("  /  ");
                        result.append(ip.getHostAddress());
                    }
                }
            }
        } catch (SocketException | SecurityException ignored) {}
        return result.length() == 0 ? "未找到局域网地址，请连接 Wi-Fi 或开启热点" : result.toString();
    }

    static void show(Context context) {
        String active = status();
        if (active != null) {
            String local = "本机  " + localAddresses() + "\n";
            AlertDialog dialog = new AlertDialog.Builder(context)
                    .setTitle("局域网双人 · 实验版")
                    .setMessage(local + active)
                    .setPositiveButton("返回菜单", null)
                    .setNegativeButton("断开联机", (d, w) -> stop()).show();
            View root = dialog.getWindow().getDecorView();
            Runnable refresh = new Runnable() {
                @Override public void run() {
                    if (!dialog.isShowing()) return;
                    String state = status();
                    if (state == null) { dialog.dismiss(); return; }
                    dialog.setMessage(local + state);
                    root.postDelayed(this, 600);
                }
            };
            dialog.setOnDismissListener(d -> root.removeCallbacks(refresh));
            root.post(refresh);
            return;
        }
        new AlertDialog.Builder(context)
                .setTitle("局域网双人 · 实验版")
                .setMessage("本机  " + localAddresses()
                        + "\n\n请在标题界面配对，两台设备使用相同版本。仅在可信 Wi-Fi 或热点下使用，数据未加密。"
                        + "\n\n配对后返回游戏，在原版联机菜单建房或搜索。联机期间暂停金手指与下屏换人。")
                .setPositiveButton("作为房主", (d, w) ->
                        connect(context, 0, 100000 + new SecureRandom().nextInt(900000)))
                .setNegativeButton("加入房主", (d, w) -> join(context))
                .setNeutralButton("取消", null).show();
    }

    private static void connect(Context context, int ip, int pin) {
        if (start(ip, pin)) show(context);
        else Toast.makeText(context, "无法开启联机，请检查局域网地址和 UDP 端口 34872",
                Toast.LENGTH_LONG).show();
    }

    private static int parseIp(String value) {
        String[] fields = value.trim().split("\\.", -1);
        if (fields.length != 4) return 0;
        int ip = 0;
        for (String field : fields) {
            if (!field.matches("[0-9]{1,3}")) return 0;
            int part = Integer.parseInt(field);
            if (part > 255) return 0;
            ip = (ip << 8) | part;
        }
        return ip;
    }

    private static void join(Context context) {
        LinearLayout box = new LinearLayout(context);
        box.setOrientation(LinearLayout.VERTICAL);
        int pad = Math.round(context.getResources().getDisplayMetrics().density * 20);
        box.setPadding(pad, 0, pad, 0);
        EditText address = new EditText(context);
        address.setSingleLine();
        address.setHint("房主 IPv4 地址");
        address.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        address.setKeyListener(android.text.method.DigitsKeyListener.getInstance("0123456789."));
        box.addView(address);
        EditText code = new EditText(context);
        code.setHint("六位配对码");
        code.setInputType(InputType.TYPE_CLASS_NUMBER);
        box.addView(code);
        AlertDialog dialog = new AlertDialog.Builder(context).setTitle("加入房主")
                .setView(box).setPositiveButton("连接", null).setNegativeButton("取消", null).show();
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            int ip = parseIp(address.getText().toString());
            String digits = code.getText().toString();
            if (ip == 0) { address.setError("请输入房主局域网地址"); return; }
            if (!digits.matches("[1-9][0-9]{5}")) { code.setError("请输入六位配对码"); return; }
            dialog.dismiss();
            connect(context, ip, Integer.parseInt(digits));
        });
    }
}
