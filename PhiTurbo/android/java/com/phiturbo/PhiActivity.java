// ============================================================
// PhiTurbo Android 壳：NativeActivity 子类
//   1. 承载 native 入口（android_main → phiMain）
//   2. 提供 SAF 文件选择（异步！）：C++ 侧 pickFileStart 发起，
//      pickFilePoll 轮询结果，全程不阻塞渲染线程
//   3. 全屏沉浸 + 绘制到刘海/挖孔区，避免侧边留黑边
//   4. 日志落盘到 Android/data/com.phiturbo/files/phiturbo.log
// ============================================================

package com.phiturbo;

import android.app.NativeActivity;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.util.Log;
import android.view.View;
import android.view.WindowManager;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

public class PhiActivity extends NativeActivity {

    private static final String TAG = "PhiTurbo";
    private static final int REQ_PICK_FILE = 1001;

    // 选择器状态：0 空闲 / 1 等待用户 / 2 有结果 / 3 取消或失败
    private static final int PICK_IDLE   = 0;
    private static final int PICK_WAIT   = 1;
    private static final int PICK_DONE   = 2;
    private static final int PICK_CANCEL = 3;

    private static PhiActivity sInstance;
    private static volatile int sPickState = PICK_IDLE;
    private static volatile String sResultPath = "";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        drawIntoCutout();
        hideSystemUi();
        sInstance = this;
        Log.i(TAG, "设备: " + Build.MANUFACTURER + " " + Build.MODEL
                + " / Android " + Build.VERSION.RELEASE
                + " (API " + Build.VERSION.SDK_INT + ")");
    }

    /** 不画到刘海/挖孔区的话，横屏时一侧会留一条黑边（OPPO 等机型实测） */
    private void drawIntoCutout() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode =
                    WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        // 从最近任务切回来 / 来电后要重新隐藏，否则导航栏又冒出来把底部挡掉
        if (hasFocus) hideSystemUi();
    }

    /** 全屏沉浸：不隐藏的话 720 高的画面会有约 120px 藏在导航栏后面 */
    private void hideSystemUi() {
        getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                        | View.SYSTEM_UI_FLAG_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    @Override
    protected void onDestroy() {
        sInstance = null;
        super.onDestroy();
    }

    // ------------------------------------------------------------
    // 文件选择（异步）
    //   旧实现里 C++ 侧原地等锁最多 180 秒，而它跑在输入回调里，
    //   系统等不到 finishInputEvent，5 秒就判「应用无响应」。现在只发起。
    // ------------------------------------------------------------

    /** C++ 侧调用：发起系统选择器，立即返回 "1"；失败返回 "" */
    public static String pickFileStart(String mime) {
        final PhiActivity act = sInstance;
        if (act == null) {
            Log.e(TAG, "pickFileStart: activity 为空");
            return "";
        }

        sResultPath = "";
        sPickState = PICK_WAIT;

        act.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                    intent.addCategory(Intent.CATEGORY_OPENABLE);
                    // 谱面包多为 zip / pez，部分机型对自定义后缀过滤很严格，统一放开
                    intent.setType("*/*");
                    intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                    act.startActivityForResult(intent, REQ_PICK_FILE);
                    Log.i(TAG, "已发起文件选择器");
                } catch (Exception e) {
                    Log.e(TAG, "启动文件选择器失败", e);
                    sPickState = PICK_CANCEL;
                }
            }
        });
        return "1";
    }

    /** C++ 侧每帧轮询："" 还在选；"@cancel" 取消；其它为本地绝对路径 */
    public static String pickFilePoll(String ignored) {
        int st = sPickState;
        if (st == PICK_WAIT) return "";
        if (st == PICK_DONE) {
            String p = sResultPath;
            sResultPath = "";
            sPickState = PICK_IDLE;
            return (p == null || p.isEmpty()) ? "@cancel" : p;
        }
        if (st == PICK_CANCEL) {
            sPickState = PICK_IDLE;
            return "@cancel";
        }
        return "@cancel";
    }

    /** C++ 侧调用：返回本应用 APK 的绝对路径（参数仅为对齐 JNI (String)->String 签名） */
    public static String apkPath(String ignored) {
        PhiActivity act = sInstance;
        return act == null ? "" : act.getPackageCodePath();
    }

    /** C++ 侧调用：日志落盘路径（外部私有目录，文件管理器可见） */
    public static String logFile(String ignored) {
        try {
            PhiActivity act = sInstance;
            if (act == null) return "";
            File dir = act.getExternalFilesDir(null);
            if (dir == null) dir = act.getFilesDir();
            if (dir == null) return "";
            if (!dir.exists() && !dir.mkdirs()) return "";
            return new File(dir, "phiturbo.log").getAbsolutePath();
        } catch (Exception e) {
            return "";
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQ_PICK_FILE) return;

        if (resultCode != RESULT_OK || data == null || data.getData() == null) {
            sPickState = PICK_CANCEL;
            return;
        }

        final Uri uri = data.getData();
        // 拷贝可能几十 MB，放后台线程，别卡 UI
        new Thread(new Runnable() {
            @Override
            public void run() {
                String path = copyToCache(uri);
                sResultPath = path;
                sPickState = (path == null || path.isEmpty()) ? PICK_CANCEL : PICK_DONE;
            }
        }, "pick-copy").start();
    }

    /** 把 content:// 拷到 cacheDir/picked/，返回绝对路径 */
    private String copyToCache(Uri uri) {
        String name = "chart";
        try (Cursor cursor = getContentResolver().query(uri, null, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                int idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (idx >= 0) {
                    String display = cursor.getString(idx);
                    if (display != null && !display.isEmpty()) name = display;
                }
            }
        } catch (Exception ignored) {
        }

        File dir = new File(getCacheDir(), "picked");
        if (!dir.exists() && !dir.mkdirs()) {
            Log.e(TAG, "无法创建缓存目录: " + dir);
            return "";
        }
        File outFile = new File(dir, name);

        try (InputStream in = getContentResolver().openInputStream(uri);
             OutputStream out = new FileOutputStream(outFile)) {
            if (in == null) return "";
            byte[] buf = new byte[64 * 1024];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        } catch (Exception e) {
            Log.e(TAG, "拷贝文件失败", e);
            return "";
        }
        Log.i(TAG, "已选中: " + outFile.getAbsolutePath());
        return outFile.getAbsolutePath();
    }
}
