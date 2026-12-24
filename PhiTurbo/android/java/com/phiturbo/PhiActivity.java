// ============================================================
// PhiTurbo Android 壳：NativeActivity 子类
//   1. 承载 native 入口（android_main → phiMain）
//   2. 提供 SAF 文件选择（异步！）：C++ 侧 pickFileStart 发起，
//      pickFilePoll 轮询结果，全程不阻塞渲染线程
//   3. 全屏沉浸 + 绘制到刘海/挖孔区，避免侧边留黑边
//   4. 底部全宽原生输入框，输入完成才一次性回传游戏（兼容各厂商输入法）
//   5. 日志落盘到 Android/data/com.phiturbo/files/phiturbo.log
// ============================================================

package com.phiturbo;

import android.animation.ValueAnimator;
import android.app.NativeActivity;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.text.Editable;
import android.text.InputFilter;
import android.text.InputType;
import android.text.TextWatcher;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.animation.DecelerateInterpolator;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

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
        // 主题里的 FLAG_FULLSCREEN 会让部分机型的 adjustResize 失效，
        // 全屏效果改由 hideSystemUi 的 SYSTEM_UI_FLAG_* 实现，键盘弹出时才能正常顶起布局。
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE
                | WindowManager.LayoutParams.SOFT_INPUT_STATE_HIDDEN);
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
        // 从最近任务切回来 / 来电后要重新隐藏，否则导航栏又冒出来把底部挡掉；
        // 输入中不要重新加 LAYOUT_HIDE_NAVIGATION，否则底部输入框会被导航栏压住。
        if (hasFocus && sTextEdit == null) hideSystemUi();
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

    /** 输入时保留沉浸，但内容区不延伸到导航栏下面，保证底部输入框完整可见 */
    private void showSystemUiForInput() {
        getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                        | View.SYSTEM_UI_FLAG_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
    }

    @Override
    protected void onDestroy() {
        hideTextInputView(this);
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

    // ------------------------------------------------------------
    // 软键盘输入：Activity 底部全宽 Material 3 原生输入栏
    //   旧的 1x1 透明 EditText 在不少厂商输入法上会丢候选词、不弹键盘、
    //   完成键不触发，而且边打字边回传会把拼音组合过程塞进游戏缓冲。
    //   现在直接挂一条左右铺满的原生输入栏（Outlined TextField 风格 +
    //   Filled Button），输入过程中不回传游戏，完成后才提交一次 @done:。
    // ------------------------------------------------------------

    private static ViewGroup sTextBar;
    private static EditText sTextEdit;
    private static ValueAnimator sLabelAnim;
    private static volatile String sTextPoll = "@idle";

    private static int dip(PhiActivity act, float dp) {
        return (int) (act.getResources().getDisplayMetrics().density * dp + 0.5f);
    }

    private static int resId(PhiActivity act, String type, String name) {
        return act.getResources().getIdentifier(name, type, act.getPackageName());
    }

    private static int phiColor(PhiActivity act, String name) {
        int id = resId(act, "color", name);
        return id != 0 ? act.getResources().getColor(id) : Color.WHITE;
    }

    private static float lerp(float a, float b, float t) {
        return a + (b - a) * t;
    }

    private static int lerpColor(int a, int b, float t) {
        return Color.argb(
                (int) lerp(Color.alpha(a), Color.alpha(b), t),
                (int) lerp(Color.red(a), Color.red(b), t),
                (int) lerp(Color.green(a), Color.green(b), t),
                (int) lerp(Color.blue(a), Color.blue(b), t));
    }

    /** Material Outlined TextField 的标签 / 描边状态，progress: 0=静止 1=浮起 */
    private static void applyLabelState(PhiActivity act, TextView label,
                                        GradientDrawable outline, float t) {
        label.setTag(t);
        label.setTextSize(TypedValue.COMPLEX_UNIT_PX,
                lerp(dip(act, 16), dip(act, 11), t));
        label.setTranslationY(lerp(0, -dip(act, 17), t));
        label.setTextColor(lerpColor(phiColor(act, "phi_on_surface_variant"),
                phiColor(act, "phi_primary"), t));
        // 浮起后给标签垫一层 surface 底色，形成 Material 描边缺口号
        label.setBackgroundColor(t > 0.8f ? phiColor(act, "phi_surface")
                : Color.TRANSPARENT);
        outline.setStroke((int) (lerp(dip(act, 1), dip(act, 2), t) + 0.5f),
                lerpColor(phiColor(act, "phi_outline"),
                        phiColor(act, "phi_primary"), t));
    }

    private static void animateLabel(final PhiActivity act, final TextView label,
                                     final GradientDrawable outline, final float target) {
        final float current = label.getTag() instanceof Float ? (Float) label.getTag() : 0.0f;
        if (Math.abs(current - target) < 0.01f) return;
        if (sLabelAnim != null) sLabelAnim.cancel();
        sLabelAnim = ValueAnimator.ofFloat(current, target);
        sLabelAnim.setDuration(160);
        sLabelAnim.setInterpolator(new DecelerateInterpolator());
        sLabelAnim.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() {
            @Override
            public void onAnimationUpdate(ValueAnimator anim) {
                applyLabelState(act, label, outline, (Float) anim.getAnimatedValue());
            }
        });
        sLabelAnim.start();
    }

    private static void hideTextInputView(PhiActivity act) {
        final EditText edit = sTextEdit;
        final ViewGroup bar = sTextBar;
        sTextEdit = null;
        sTextBar = null;
        if (sLabelAnim != null) {
            sLabelAnim.cancel();
            sLabelAnim = null;
        }
        if (edit != null) {
            InputMethodManager imm = (InputMethodManager) act.getSystemService(
                    Context.INPUT_METHOD_SERVICE);
            if (imm != null) imm.hideSoftInputFromWindow(edit.getWindowToken(), 0);
            edit.clearFocus();
        }
        if (bar != null) {
            ViewGroup parent = (ViewGroup) bar.getParent();
            if (parent != null) parent.removeView(bar);
        }
        if (act != null) act.hideSystemUi();
    }

    /** 用户确认输入完毕：只提交一次，收起键盘并移除输入栏 */
    private static void commitTextInput(PhiActivity act, String text) {
        if (sTextEdit == null) return;
        sTextPoll = "@done:" + (text == null ? "" : text);
        hideTextInputView(act);
    }

    /** C++ 侧调用：显示底部 Material 输入栏，initial 为编辑框初值 */
    public static String showTextInput(final String initial) {
        final PhiActivity act = sInstance;
        if (act == null) return "";
        final String seed = initial == null ? "" : initial;
        act.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                hideTextInputView(act);
                sTextPoll = "@idle";
                act.showSystemUiForInput();

                final LinearLayout bar = new LinearLayout(act);
                bar.setOrientation(LinearLayout.HORIZONTAL);
                bar.setGravity(Gravity.CENTER_VERTICAL);
                int barBg = resId(act, "drawable", "phi_input_bar_bg");
                if (barBg != 0) bar.setBackgroundResource(barBg);
                else bar.setBackgroundColor(phiColor(act, "phi_surface"));
                bar.setElevation(dip(act, 8));
                bar.setPadding(dip(act, 12), dip(act, 8), dip(act, 12), dip(act, 8));
                bar.setMinimumHeight(dip(act, 68));
                bar.setClickable(true);       // 点输入栏空白处不要穿透到 GL 画面
                bar.setFocusable(false);

                // ---- Outlined TextField 容器 ----
                final GradientDrawable outline = new GradientDrawable();
                outline.setShape(GradientDrawable.RECTANGLE);
                outline.setColor(phiColor(act, "phi_surface_container"));
                outline.setCornerRadius(dip(act, 12));
                outline.setStroke(dip(act, 1), phiColor(act, "phi_outline"));

                final FrameLayout field = new FrameLayout(act);
                field.setBackground(outline);
                field.setClickable(true);
                field.setFocusable(false);

                final EditText edit = new EditText(act);
                edit.setBackgroundColor(Color.TRANSPARENT);
                edit.setTextColor(phiColor(act, "phi_on_surface"));
                edit.setTextSize(TypedValue.COMPLEX_UNIT_PX, dip(act, 16));
                edit.setPadding(dip(act, 14), dip(act, 22), dip(act, 14), dip(act, 8));
                edit.setSingleLine(true);
                edit.setFilters(new InputFilter[] { new InputFilter.LengthFilter(72) });
                edit.setInputType(InputType.TYPE_CLASS_TEXT
                        | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
                // 横屏下禁止全屏/抽取式键盘，避免输入法把底部输入栏整个盖住
                edit.setImeOptions(EditorInfo.IME_ACTION_DONE
                        | EditorInfo.IME_FLAG_NO_EXTRACT_UI
                        | EditorInfo.IME_FLAG_NO_FULLSCREEN);
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    edit.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
                }
                edit.setText(seed);
                edit.setSelection(edit.getText().length());

                final TextView label = new TextView(act);
                label.setText("玩家名 / 等级 / RKS");
                label.setTextSize(TypedValue.COMPLEX_UNIT_PX, dip(act, 16));
                label.setTextColor(phiColor(act, "phi_on_surface_variant"));
                label.setPadding(dip(act, 4), 0, dip(act, 4), 0);
                label.setClickable(true);
                label.setOnClickListener(new View.OnClickListener() {
                    @Override
                    public void onClick(View v) { edit.requestFocus(); }
                });

                FrameLayout.LayoutParams ep = new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.MATCH_PARENT);
                field.addView(edit, ep);
                FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        Gravity.CENTER_VERTICAL | Gravity.START);
                lp.leftMargin = dip(act, 14);
                field.addView(label, lp);

                // 初值非空时标签直接处于浮起态，无过渡动画
                applyLabelState(act, label, outline, seed.isEmpty() ? 0.0f : 1.0f);

                // 仅驱动浮动标签动画，绝不把中间文本回传游戏
                edit.addTextChangedListener(new TextWatcher() {
                    @Override public void beforeTextChanged(CharSequence s, int a, int b, int c) {}
                    @Override public void onTextChanged(CharSequence s, int a, int b, int c) {}
                    @Override public void afterTextChanged(Editable s) {
                        animateLabel(act, label, outline,
                                edit.hasFocus() || s.length() > 0 ? 1.0f : 0.0f);
                    }
                });
                edit.setOnFocusChangeListener(new View.OnFocusChangeListener() {
                    @Override
                    public void onFocusChange(View v, boolean hasFocus) {
                        animateLabel(act, label, outline,
                                hasFocus || !edit.getText().toString().isEmpty() ? 1.0f : 0.0f);
                    }
                });

                // ---- Material 3 Filled Button（圆角 + 波纹）----
                final Button done = new Button(act);
                done.setText("完成");
                done.setTextColor(phiColor(act, "phi_on_primary"));
                done.setTextSize(TypedValue.COMPLEX_UNIT_PX, dip(act, 15));
                int doneBg = resId(act, "drawable", "phi_done_ripple");
                if (doneBg != 0) done.setBackgroundResource(doneBg);
                done.setElevation(dip(act, 2));
                done.setMinWidth(dip(act, 88));
                done.setMinHeight(dip(act, 44));
                done.setPadding(dip(act, 20), 0, dip(act, 20), 0);
                done.setOnClickListener(new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        commitTextInput(act, edit.getText().toString());
                    }
                });

                edit.setOnEditorActionListener(new TextView.OnEditorActionListener() {
                    @Override
                    public boolean onEditorAction(TextView v, int actionId, KeyEvent event) {
                        if (actionId == EditorInfo.IME_ACTION_DONE
                                || (event != null && event.getKeyCode() == KeyEvent.KEYCODE_ENTER
                                    && event.getAction() == KeyEvent.ACTION_UP)) {
                            commitTextInput(act, v.getText().toString());
                            return true;
                        }
                        return false;
                    }
                });
                // 硬件键盘 / 不触发 IME_ACTION_DONE 的输入法，兜底接一次回车
                edit.setOnKeyListener(new View.OnKeyListener() {
                    @Override
                    public boolean onKey(View v, int keyCode, KeyEvent event) {
                        if (keyCode == KeyEvent.KEYCODE_ENTER
                                && event.getAction() == KeyEvent.ACTION_UP) {
                            commitTextInput(act, ((EditText) v).getText().toString());
                            return true;
                        }
                        return false;
                    }
                });

                LinearLayout.LayoutParams fp = new LinearLayout.LayoutParams(
                        0, dip(act, 52), 1.0f);
                fp.setMarginEnd(dip(act, 10));   // API 21+，等价 marginRight
                bar.addView(field, fp);
                LinearLayout.LayoutParams bp = new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
                bp.gravity = Gravity.CENTER_VERTICAL;
                bar.addView(done, bp);

                // 左右铺满、贴在 Activity 底部；adjustResize 会把它顶到软键盘上方
                FrameLayout.LayoutParams barLp = new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM);
                ViewGroup decor = (ViewGroup) act.getWindow().getDecorView();
                decor.addView(bar, barLp);
                sTextBar = bar;
                sTextEdit = edit;
                edit.requestFocus();

                final InputMethodManager imm = (InputMethodManager) act.getSystemService(
                        Context.INPUT_METHOD_SERVICE);
                if (imm != null) imm.showSoftInput(edit, InputMethodManager.SHOW_IMPLICIT);
                // 部分机型首次 attach 时 showSoftInput 会被吞掉，延迟补一次
                edit.postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        if (sTextEdit != edit || !edit.hasFocus()) return;
                        InputMethodManager m = (InputMethodManager) act.getSystemService(
                                Context.INPUT_METHOD_SERVICE);
                        if (m != null) m.showSoftInput(edit, InputMethodManager.SHOW_IMPLICIT);
                    }
                }, 150);
            }
        });
        return "1";
    }

    /** C++ 侧调用：收起键盘并移除底部输入框（参数仅用于对齐 JNI 签名） */
    public static String hideTextInput(String ignored) {
        final PhiActivity act = sInstance;
        if (act == null) return "";
        act.runOnUiThread(new Runnable() {
            @Override
            public void run() { hideTextInputView(act); }
        });
        return "1";
    }

    /** C++ 侧每帧轮询：@idle / @done:xxx；@done 只返回一次（参数仅用于对齐 JNI 签名） */
    public static synchronized String pollTextInput(String ignored) {
        String r = sTextPoll;
        sTextPoll = "@idle";
        return r == null ? "@idle" : r;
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
