package com.hcu.port;
import android.os.Environment;
import java.io.File;
import java.io.IOException;
final class GamePaths {
    static final File ROOT = new File(Environment.getExternalStorageDirectory(), "Games/HardCorpsUprising");
    static final File GAME = new File(ROOT, "game");
    static final String XEX_SHA256 = "530ede8ed5271051a2ab19c077a97fb167e4f30b094c292e8f59d37d0d2069dc";
    static void prepare() throws IOException {
        for (String name : new String[]{"game", "user_data", "cache", "logs",
                "Content/0000000000000000/58410A18/00000002"}) {
            File directory = new File(ROOT, name);
            if (!directory.isDirectory() && !directory.mkdirs()) throw new IOException("无法创建目录：" + directory);
        }
    }
    private GamePaths() {}
}
