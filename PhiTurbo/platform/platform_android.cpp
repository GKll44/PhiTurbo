// ============================================================
// Android 端实现
//   - EGL + GLES3 上下文
//   - native_app_glue 消息循环：电源/窗口/触摸
//   - 触屏合成鼠标事件，游戏侧的输入模型不用改
//   - APK 内的 assets/ 首次启动释放到内部存储，之后按普通文件读取
//   - 文件选择走 Java 侧 PhiActivity（SAF），选中后由 Java 拷贝到缓存目录
// ============================================================

#include "platform.h"
#include "platform_zip.h"
#include "pointer_input.h"
#include "glfw_compat.h"
#include "gfx/gl_ff.h"

#include <android/log.h>
#include <android_native_app_glue.h>
#include <android/asset_manager.h>
#include <android/input.h>
#include <android/native_window.h>
#include <android/configuration.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <jni.h>

#include <chrono>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <unistd.h>
#include <thread>
#include <filesystem>
#include <sys/stat.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "PhiTurbo", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN,  "PhiTurbo", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PhiTurbo", __VA_ARGS__)

// 游戏主函数（定义在 PhiTurbo.cpp）
int phiMain();

namespace {

struct AndroidWindow {
    int dummy = 0;
};

AndroidWindow g_windowObj;
GLFWwindow* g_window = reinterpret_cast<GLFWwindow*>(&g_windowObj);

struct android_app* g_app = nullptr;

EGLDisplay g_eglDisplay = EGL_NO_DISPLAY;
EGLSurface g_eglSurface = EGL_NO_SURFACE;
EGLContext g_eglContext = EGL_NO_CONTEXT;
EGLConfig  g_eglConfig  = nullptr;

int g_width = 0;
int g_height = 0;

bool g_shouldClose = false;
bool g_hintSamples = 0;

// 前台焦点：响铃 / 下拉状态栏 / 切后台都会夺走焦点。
// g_focusLostPending 用原子，因为生命周期回调与游戏主循环可能不在同一线程。
std::atomic<bool> g_appFocused{true};
std::atomic<bool> g_focusLostPending{false};

// 输入
double g_mouseX = 0.0, g_mouseY = 0.0;
bool   g_mouseDown = false;
bool   g_mouseDownPrev = false;

GLFWframebuffersizefun g_sizeCb = nullptr;
GLFWcursorposfun       g_cursorCb = nullptr;
GLFWmousebuttonfun     g_buttonCb = nullptr;
GLFWcharfun            g_charCb = nullptr;   // 软键盘输入 → 玩家名编辑框
GLFWkeyfun             g_keyCb = nullptr;    // 退格 / 完成键

std::string g_assetRoot;
std::string g_writableRoot;

double nowSeconds() {
    using namespace std::chrono;
    static const steady_clock::time_point t0 = steady_clock::now();
    return duration<double>(steady_clock::now() - t0).count();
}

// 泵一次 android_app 事件循环（生命周期 + 输入）。
// 游戏跑起来之后，输入事件全靠主循环里的 glfwPollEvents 触发这里派发；
// 不泵的话触摸事件会一直挂在 InputQueue 里不 finish，系统 5 秒后直接 ANR。
void pumpLooperOnce(int timeoutMs) {
    if (!g_app) return;
    int events = 0;
    struct android_poll_source* source = nullptr;
    if (ALooper_pollOnce(timeoutMs, nullptr, &events, (void**)&source) >= 0) {
        if (source) source->process(g_app, source);
    }
}

// ---------------- EGL ----------------

bool initEGL(ANativeWindow* nativeWindow) {
    if (g_eglDisplay != EGL_NO_DISPLAY && g_eglSurface != EGL_NO_SURFACE) return true;

    if (g_eglDisplay == EGL_NO_DISPLAY) {
        g_eglDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (g_eglDisplay == EGL_NO_DISPLAY) { LOGE("eglGetDisplay 失败"); return false; }
        if (!eglInitialize(g_eglDisplay, nullptr, nullptr)) { LOGE("eglInitialize 失败"); return false; }
    }

    // 配置需求按“理想 → 保底”排序逐级降级。
    // 各家 GPU/驱动对 深度位宽、模板、MSAA 的组合支持差别很大，
    // 硬绑一套属性会在部分机型上直接拿不到 config（例如只给 ES2 的模拟器镜像）。
    struct ConfigReq {
        const char* label;
        int r, g, b, a;
        int depth, stencil;
        int samples;
    };
    static const ConfigReq kReqs[] = {
        { "RGBA8+depth24+stencil8+MSAA4", 8, 8, 8, 8, 24, 8, g_hintSamples > 0 ? 4 : 0 },
        { "RGBA8+depth24+stencil8",       8, 8, 8, 8, 24, 8, 0 },
        { "RGBA8+depth16+stencil8",       8, 8, 8, 8, 16, 8, 0 },
        { "RGBA8+depth24",                8, 8, 8, 8, 24, 0, 0 },
        { "RGB8+depth16",                 8, 8, 8, 0, 16, 0, 0 },
        { "默认窗口配置",                  0, 0, 0, 0,  0, 0, 0 },
    };

    for (const ConfigReq& req : kReqs) {
        EGLint attribs[32];
        int n = 0;
        attribs[n++] = EGL_RENDERABLE_TYPE; attribs[n++] = EGL_OPENGL_ES3_BIT;
        attribs[n++] = EGL_SURFACE_TYPE;    attribs[n++] = EGL_WINDOW_BIT;
        if (req.r) { attribs[n++] = EGL_RED_SIZE;   attribs[n++] = req.r; }
        if (req.g) { attribs[n++] = EGL_GREEN_SIZE; attribs[n++] = req.g; }
        if (req.b) { attribs[n++] = EGL_BLUE_SIZE;  attribs[n++] = req.b; }
        if (req.a) { attribs[n++] = EGL_ALPHA_SIZE; attribs[n++] = req.a; }
        if (req.depth)   { attribs[n++] = EGL_DEPTH_SIZE;   attribs[n++] = req.depth; }
        if (req.stencil) { attribs[n++] = EGL_STENCIL_SIZE; attribs[n++] = req.stencil; }
        attribs[n++] = EGL_SAMPLE_BUFFERS; attribs[n++] = req.samples > 0 ? 1 : 0;
        attribs[n++] = EGL_SAMPLES;        attribs[n++] = req.samples;
        attribs[n++] = EGL_NONE;

        EGLConfig config = nullptr;
        EGLint numConfigs = 0;
        if (!eglChooseConfig(g_eglDisplay, attribs, &config, 1, &numConfigs) || numConfigs == 0) {
            LOGW("EGL 配置 [%s] 不可用 (numConfigs=%d)", req.label, numConfigs);
            continue;
        }

        // 上下文单独建：ES3 拿不到就整体失败（渲染管线依赖 VAO / GLSL ES 3.00）
        if (g_eglContext == EGL_NO_CONTEXT) {
            const EGLint contextAttribs[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
            g_eglContext = eglCreateContext(g_eglDisplay, config, EGL_NO_CONTEXT, contextAttribs);
            if (g_eglContext == EGL_NO_CONTEXT) {
                LOGW("eglCreateContext(GLES3) 失败 [%s]", req.label);
                continue;
            }
        }

        g_eglSurface = eglCreateWindowSurface(g_eglDisplay, config, nativeWindow, nullptr);
        if (g_eglSurface == EGL_NO_SURFACE) {
            LOGW("eglCreateWindowSurface 失败 [%s]", req.label);
            continue;
        }
        if (!eglMakeCurrent(g_eglDisplay, g_eglSurface, g_eglSurface, g_eglContext)) {
            LOGE("eglMakeCurrent 失败 [%s]", req.label);
            eglDestroySurface(g_eglDisplay, g_eglSurface);
            g_eglSurface = EGL_NO_SURFACE;
            continue;
        }

        g_eglConfig = config;
        EGLint gotSamples = 0, gotStencil = 0, gotDepth = 0;
        eglGetConfigAttrib(g_eglDisplay, config, EGL_SAMPLES, &gotSamples);
        eglGetConfigAttrib(g_eglDisplay, config, EGL_STENCIL_SIZE, &gotStencil);
        eglGetConfigAttrib(g_eglDisplay, config, EGL_DEPTH_SIZE, &gotDepth);
        LOGI("EGL 就绪 [%s] 实际 samples=%d depth=%d stencil=%d",
             req.label, gotSamples, gotDepth, gotStencil);
        return true;
    }

    LOGE("找不到可用的 EGL 配置：设备可能不支持 OpenGL ES 3.0");
    return false;
}

void destroyEGLSurface() {
    if (g_eglDisplay == EGL_NO_DISPLAY) return;
    if (g_eglSurface != EGL_NO_SURFACE) {
        eglMakeCurrent(g_eglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroySurface(g_eglDisplay, g_eglSurface);
        g_eglSurface = EGL_NO_SURFACE;
    }
}

void updateSizeFromWindow() {
    if (!g_app || !g_app->window) return;
    const int w = ANativeWindow_getWidth(g_app->window);
    const int h = ANativeWindow_getHeight(g_app->window);
    if (w == g_width && h == g_height) return;
    g_width = w;
    g_height = h;
    LOGI("surface size %dx%d", w, h);
    if (g_sizeCb) g_sizeCb(g_window, w, h);
}

// ---------------- 触摸 → 多指针 ----------------
// 每根手指都按系统给的 pointerId 独立上报，判定层自己按 id 分槽。
// 同时保留"第一根手指 = 鼠标左键"的旧通道给 UI（开始界面按钮 / 滑条 / 暂停菜单）。

static int g_uiPointerId = -1;

int32_t handleInput(android_app* app, AInputEvent* event) {
    if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION) return 0;

    const int32_t action = AMotionEvent_getAction(event);
    const int32_t masked = action & AMOTION_EVENT_ACTION_MASK;
    const size_t pointerIndex = (size_t)((action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK)
                                         >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
    const size_t pointerCount = (size_t)AMotionEvent_getPointerCount(event);

    auto emitUiPress = [&](int pid, float x, float y) {
        if (g_uiPointerId >= 0) return;      // 已经有主手指了，其余手指不驱动 UI
        g_uiPointerId = pid;
        g_mouseX = x; g_mouseY = y;
        g_mouseDown = true;
        if (g_cursorCb) g_cursorCb(g_window, g_mouseX, g_mouseY);
        if (g_buttonCb) g_buttonCb(g_window, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
    };
    auto emitUiRelease = [&](int pid) {
        if (pid != g_uiPointerId) return;
        g_uiPointerId = -1;
        g_mouseDown = false;
        if (g_buttonCb) g_buttonCb(g_window, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
    };

    switch (masked) {
        case AMOTION_EVENT_ACTION_DOWN:
        case AMOTION_EVENT_ACTION_POINTER_DOWN: {
            const int pid = AMotionEvent_getPointerId(event, pointerIndex);
            const float x = AMotionEvent_getX(event, pointerIndex);
            const float y = AMotionEvent_getY(event, pointerIndex);
            pfPushPointer(pid, PHI_POINTER_DOWN, x, y);
            emitUiPress(pid, x, y);
            break;
        }

        case AMOTION_EVENT_ACTION_UP:
        case AMOTION_EVENT_ACTION_POINTER_UP: {
            const int pid = AMotionEvent_getPointerId(event, pointerIndex);
            pfPushPointer(pid, PHI_POINTER_UP,
                          AMotionEvent_getX(event, pointerIndex),
                          AMotionEvent_getY(event, pointerIndex));
            emitUiRelease(pid);
            break;
        }

        case AMOTION_EVENT_ACTION_MOVE: {
            for (size_t i = 0; i < pointerCount; ++i) {
                const int pid = AMotionEvent_getPointerId(event, i);
                const float x = AMotionEvent_getX(event, i);
                const float y = AMotionEvent_getY(event, i);
                pfPushPointer(pid, PHI_POINTER_MOVE, x, y);
                if (pid == g_uiPointerId) {
                    g_mouseX = x; g_mouseY = y;
                    if (g_cursorCb) g_cursorCb(g_window, g_mouseX, g_mouseY);
                }
            }
            break;
        }

        case AMOTION_EVENT_ACTION_CANCEL: {
            for (size_t i = 0; i < pointerCount; ++i) {
                const int pid = AMotionEvent_getPointerId(event, i);
                pfPushPointer(pid, PHI_POINTER_UP,
                              AMotionEvent_getX(event, i),
                              AMotionEvent_getY(event, i));
            }
            if (g_uiPointerId >= 0) emitUiRelease(g_uiPointerId);
            break;
        }

        default:
            break;
    }

    (void)app;
    return 1;
}

// ---------------- 资源释放 ----------------

void ensureDirRecursive(const std::string& path) {
    std::string cur;
    for (size_t i = 0; i < path.size(); ++i) {
        cur += path[i];
        if (path[i] == '/' && cur.size() > 1) mkdir(cur.c_str(), 0755);
    }
    if (!path.empty()) mkdir(path.c_str(), 0755);
}

// 把 APK 里的 assets/<dir>/ 全量拷到 dstRoot 下（递归）
void copyAssetDir(AAssetManager* mgr, const std::string& dstDir, const std::string& srcDir) {
    ensureDirRecursive(dstDir);

    AAssetDir* dir = AAssetManager_openDir(mgr, srcDir.c_str());
    if (!dir) return;

    // NDK 的 AAssetDir_getNextFileName 不保证只返回“直接子项”，
    // 实测会给出 "UI/A.png" 这种带斜杠的相对路径。按第一个路径分量拆开：
    // 没有斜杠的是文件，有斜杠的首段是子目录。
    std::vector<std::string> files;
    std::vector<std::string> subDirs;
    const char* entry = nullptr;
    while ((entry = AAssetDir_getNextFileName(dir)) != nullptr) {
        const std::string name(entry);
        const size_t slash = name.find('/');
        if (slash == std::string::npos) {
            files.push_back(name);
        } else {
            const std::string first = name.substr(0, slash);
            bool seen = false;
            for (const std::string& d : subDirs) {
                if (d == first) { seen = true; break; }
            }
            if (!seen) subDirs.push_back(first);
        }
    }
    AAssetDir_close(dir);

    for (const std::string& name : files) {
        const std::string srcPath = srcDir.empty() ? name : srcDir + "/" + name;
        AAsset* asset = AAssetManager_open(mgr, srcPath.c_str(), AASSET_MODE_STREAMING);
        if (!asset) continue;
        FILE* out = fopen((dstDir + "/" + name).c_str(), "wb");
        if (out) {
            char buf[32 * 1024];
            int n;
            while ((n = AAsset_read(asset, buf, sizeof(buf))) > 0) {
                fwrite(buf, 1, (size_t)n, out);
            }
            fclose(out);
        }
        AAsset_close(asset);
    }

    for (const std::string& sub : subDirs) {
        const std::string srcPath = srcDir.empty() ? sub : srcDir + "/" + sub;
        copyAssetDir(mgr, dstDir + "/" + sub, srcPath);
    }
}

// 前向声明：prepareAssets 里要用（实现在文件后部）
std::string callJavaString(const char* method, const char* arg);

void prepareAssets() {
    if (!g_app || !g_app->activity) return;
    if (g_writableRoot.empty()) {
        // internalDataPath 形如 /data/user/0/<pkg>/files
        const char* dataPath = g_app->activity->internalDataPath;
        g_writableRoot = (dataPath && *dataPath) ? dataPath : "/data/local/tmp";
    }
    g_assetRoot = g_writableRoot;

    // 只在版本变化时重新释放，避免每次启动都拷 20+MB
    const std::string marker = g_assetRoot + "/.assets_v4";
    if (pfFileExists(marker)) {
        LOGI("assets 已释放: %s", g_assetRoot.c_str());
    } else {
        LOGI("首次启动，释放 assets → %s", g_assetRoot.c_str());

        // 清掉可能残留的旧布局，避免层次混在一起
        std::error_code ec;
        std::filesystem::remove_all(g_assetRoot + "/assets", ec);
        std::filesystem::remove_all(g_assetRoot + "/res", ec);

        // 直接从 APK 里解，不走 AssetManager：
        // AAssetDir 的枚举在不同实现下不一致（拿不到子目录 / 返回带斜杠的路径），
        // 用内置 miniz 读 APK 是确定性的，且 APK 里就是 assets/assets/**、
        // assets/res/**，剥掉 "assets/" 前缀正好得到 files/assets/**、files/res/**。
        const std::string apk = callJavaString("apkPath", "");
        bool ok = false;
        if (!apk.empty()) {
            // 24MB 资源边解边写，在同一线程里跑十几秒会让事件循环彻底停摆
            // （真机上启动点击事件一直不 finish → 直接 ANR）。
            // 解压丢给工作线程，主线程继续泵事件。
            std::atomic<bool> done{false};
            std::atomic<bool> okFlag{false};
            std::thread worker([&apk, &done, &okFlag] {
                okFlag = pfZipExtractPrefixTo(apk, "assets/", g_assetRoot);
                done = true;
            });
            const double t0 = nowSeconds();
            int ticks = 0;
            while (!done) {
                pumpLooperOnce(16);
                if (++ticks % 60 == 0) {
                    LOGI("解压资源中… 已用 %.1fs", nowSeconds() - t0);
                }
            }
            worker.join();
            ok = okFlag.load();
            LOGI("从 APK 释放资源: %s (%s, %.1fs)", apk.c_str(),
                 ok ? "成功" : "失败", nowSeconds() - t0);
        } else {
            LOGW("拿不到 APK 路径，退回 AssetManager");
            AAssetManager* mgr = g_app->activity->assetManager;
            copyAssetDir(mgr, g_assetRoot + "/assets", "assets");
            copyAssetDir(mgr, g_assetRoot + "/res", "res");
            ok = true;
        }

        if (ok) {
            FILE* f = fopen(marker.c_str(), "wb");
            if (f) { fputc('1', f); fclose(f); }
        }
    }

    // 后续所有相对路径（"assets/xxx"、"res/xxx"）都以内部存储为根，
    // 每次启动都要设，不能只在首次释放时设。
    if (chdir(g_assetRoot.c_str()) != 0) {
        LOGE("chdir 失败: %s", g_assetRoot.c_str());
    } else {
        LOGI("工作目录: %s", g_assetRoot.c_str());
    }
}

// ---------------- Java 桥（文件选择）----------------

JavaVM* g_vm = nullptr;

jclass findActivityClass(JNIEnv* env) {
    if (!g_app || !g_app->activity) return nullptr;
    return env->GetObjectClass(g_app->activity->clazz);
}

std::string callJavaString(const char* method, const char* arg) {
    if (!g_vm || !g_app || !g_app->activity) return std::string();

    JNIEnv* env = nullptr;
    bool attached = false;
    if (g_vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (g_vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return std::string();
        attached = true;
    }

    std::string result;
    jclass cls = findActivityClass(env);
    if (cls) {
        jmethodID mid = env->GetStaticMethodID(cls, method, "(Ljava/lang/String;)Ljava/lang/String;");
        if (!mid) {
            env->ExceptionClear();
        } else {
            jstring jarg = env->NewStringUTF(arg ? arg : "");
            jstring jret = (jstring)env->CallStaticObjectMethod(cls, mid, jarg);
            if (env->ExceptionCheck()) {
                env->ExceptionDescribe();
                env->ExceptionClear();
            }
            if (jret) {
                const char* utf = env->GetStringUTFChars(jret, nullptr);
                if (utf) { result = utf; env->ReleaseStringUTFChars(jret, utf); }
                env->DeleteLocalRef(jret);
            }
            env->DeleteLocalRef(jarg);
        }
    }

    if (attached) g_vm->DetachCurrentThread();
    return result;
}

}  // namespace

// ============================================================
// glfw 子集实现
// ============================================================

int glfwInit(void) { return 1; }

void glfwTerminate(void) {
    destroyEGLSurface();
    if (g_eglDisplay != EGL_NO_DISPLAY) {
        if (g_eglContext != EGL_NO_CONTEXT) eglDestroyContext(g_eglDisplay, g_eglContext);
        eglTerminate(g_eglDisplay);
    }
    g_eglDisplay = EGL_NO_DISPLAY;
    g_eglContext = EGL_NO_CONTEXT;
}

void glfwWindowHint(int hint, int value) {
    if (hint == GLFW_SAMPLES) g_hintSamples = value;
}

GLFWwindow* glfwCreateWindow(int width, int height, const char* title,
                             void* monitor, void* share) {
    (void)width; (void)height; (void)title; (void)monitor; (void)share;
    if (!g_app || !g_app->window) {
        LOGE("glfwCreateWindow: 还没有可用的 ANativeWindow");
        return nullptr;
    }
    if (!initEGL(g_app->window)) return nullptr;
    updateSizeFromWindow();
    return g_window;
}

void glfwDestroyWindow(GLFWwindow* window) { (void)window; }

void glfwMakeContextCurrent(GLFWwindow* window) {
    (void)window;
    if (g_eglDisplay != EGL_NO_DISPLAY && g_eglSurface != EGL_NO_SURFACE) {
        eglMakeCurrent(g_eglDisplay, g_eglSurface, g_eglSurface, g_eglContext);
    }
}

GLFWwindow* glfwGetCurrentContext(void) { return g_window; }

void glfwSwapBuffers(GLFWwindow* window) {
    (void)window;
    if (g_eglDisplay != EGL_NO_DISPLAY && g_eglSurface != EGL_NO_SURFACE) {
        eglSwapBuffers(g_eglDisplay, g_eglSurface);
    }
}

void glfwPollEvents(void) {
    // 游戏主循环每帧调一次：真正把 Android 的事件队列推进起来。
    // （之前这里是空实现，触摸事件永远不被消费 → 真机一碰就「没有响应」）
    pumpLooperOnce(0);
    if (g_app && g_app->destroyRequested) g_shouldClose = true;
}

int glfwWindowShouldClose(GLFWwindow* window) {
    (void)window;
    return g_shouldClose ? 1 : 0;
}

void glfwSetWindowShouldClose(GLFWwindow* window, int value) {
    (void)window;
    g_shouldClose = value != 0;
}

double glfwGetTime(void) { return nowSeconds(); }

void glfwGetFramebufferSize(GLFWwindow* window, int* w, int* h) {
    (void)window;
    if (w) *w = g_width;
    if (h) *h = g_height;
}

void glfwGetCursorPos(GLFWwindow* window, double* x, double* y) {
    (void)window;
    if (x) *x = g_mouseX;
    if (y) *y = g_mouseY;
}

int glfwGetMouseButton(GLFWwindow* window, int button) {
    (void)window;
    return (button == GLFW_MOUSE_BUTTON_LEFT && g_mouseDown) ? GLFW_PRESS : GLFW_RELEASE;
}

int glfwGetKey(GLFWwindow* window, int key) {
    (void)window; (void)key;
    return GLFW_RELEASE;   // 移动端没有键盘，调试跳转键自然失效
}

int glfwGetWindowAttrib(GLFWwindow* window, int attrib) {
    (void)window;
    if (attrib == GLFW_SAMPLES) return g_hintSamples;
    return 0;
}

void glfwSetFramebufferSizeCallback(GLFWwindow* window, GLFWframebuffersizefun cb) {
    (void)window;
    g_sizeCb = cb;
    if (cb && g_width > 0 && g_height > 0) cb(g_window, g_width, g_height);
}

void glfwSetCursorPosCallback(GLFWwindow* window, GLFWcursorposfun cb) {
    (void)window;
    g_cursorCb = cb;
}

void glfwSetMouseButtonCallback(GLFWwindow* window, GLFWmousebuttonfun cb) {
    (void)window;
    g_buttonCb = cb;
}

void glfwSetCharCallback(GLFWwindow* window, GLFWcharfun cb) {
    (void)window;
    g_charCb = cb;
}

void glfwSetKeyCallback(GLFWwindow* window, GLFWkeyfun cb) {
    (void)window;
    g_keyCb = cb;
}

// ============================================================
// platform.h 实现
// ============================================================

double pfTime() { return nowSeconds(); }

std::string pfAssetRoot() {
    return g_assetRoot.empty() ? std::string(".") : g_assetRoot;
}

std::string pfWritableRoot() {
    return g_writableRoot.empty() ? std::string(".") : g_writableRoot;
}

std::string pfAssetPath(const char* rel) {
    if (!rel || !*rel) return std::string();
    return std::string(rel);
}

std::string pfOpenFileDialog(const char* title, const char* filter) {
    // 注意：Android 上千万别同步等结果。选择器是另一个 Activity，
    // 这里发生在输入回调里，一阻塞就没法 finishInputEvent → 系统判无响应。
    // 上层 UI 已经改走 pfPickStart / pfPickPoll，这个同步接口只做成"发起即返回"。
    (void)title;
    if (!pfPickStart(filter ? filter : "*/*")) {
        LOGW("pfOpenFileDialog: 发起选择器失败");
    }
    LOGW("pfOpenFileDialog 被同步调用，已降级为异步发起；本次返回空路径");
    return std::string();
}

std::string pfSelectFolderDialog(const char* title) {
    (void)title;
    // SAF 只能选文件，目录选择在移动端统一走"选压缩包"
    return std::string();
}

std::string pfMaterializePicked(const std::string& picked) {
    return picked;   // Java 侧已经拷贝成真实路径
}

// ---------------- 异步文件选择 ----------------

bool pfPickStart(const char* filter) {
    const std::string r = callJavaString("pickFileStart", filter ? filter : "*/*");
    LOGI("pickFileStart → %s", r.empty() ? "(空)" : r.c_str());
    return !r.empty() && r != "0";
}

int pfPickPoll(std::string& out) {
    const std::string r = callJavaString("pickFilePoll", "");
    if (r.empty()) return 0;          // 用户还在选择器里
    if (r == "@cancel") return 2;     // 取消 / 失败
    out = r;
    return 1;
}

// ---------------- 软键盘文本输入 ----------------
// Java 侧 EditText 的 TextWatcher 把文本变化写进静态字段，C++ 每帧取回，
// 按 UTF-8 码点做增量 diff，再转成桌面同款 char/backspace/enter 回调。
// 这样开始界面的编辑缓冲、字节上限、UTF-8 裁剪逻辑一个字都不用改。

static std::string g_lastInputText;

static std::vector<size_t> utf8CodepointOffsets(const std::string& s) {
    std::vector<size_t> offsets;
    for (size_t i = 0; i < s.size(); ) {
        offsets.push_back(i);
        const unsigned char c = (unsigned char)s[i];
        size_t n = 1;
        if ((c & 0xE0) == 0xC0) n = 2;
        else if ((c & 0xF0) == 0xE0) n = 3;
        else if ((c & 0xF8) == 0xF0) n = 4;
        const size_t left = s.size() - i;
        i += (n < left) ? n : left;
    }
    offsets.push_back(s.size());   // 末尾哨兵，码点数 = size()-1
    return offsets;
}

static unsigned int utf8DecodeAt(const std::string& s, size_t at) {
    const unsigned char c0 = (unsigned char)s[at];
    if (c0 < 0x80) return c0;
    const unsigned char c1 = at + 1 < s.size() ? (unsigned char)s[at + 1] : 0;
    const unsigned char c2 = at + 2 < s.size() ? (unsigned char)s[at + 2] : 0;
    const unsigned char c3 = at + 3 < s.size() ? (unsigned char)s[at + 3] : 0;
    if ((c0 & 0xE0) == 0xC0) return ((c0 & 0x1F) << 6) | (c1 & 0x3F);
    if ((c0 & 0xF0) == 0xE0) return ((c0 & 0x0F) << 12) | ((c1 & 0x3F) << 6) | (c2 & 0x3F);
    if ((c0 & 0xF8) == 0xF0) return ((c0 & 0x07) << 18) | ((c1 & 0x3F) << 12) |
                                    ((c2 & 0x3F) << 6) | (c3 & 0x3F);
    return 0xFFFD;
}

void pfShowTextInput(bool show, const char* initialText) {
    if (show) {
        // 先对齐基线，Java 侧回填初值时不会再产生回显事件
        g_lastInputText = initialText ? initialText : "";
        callJavaString("showTextInput", g_lastInputText.c_str());
    } else {
        callJavaString("hideTextInput", "");
        g_lastInputText.clear();
    }
}

void pfPollTextInput() {
    if (!g_charCb && !g_keyCb) return;
    const std::string r = callJavaString("pollTextInput", "");
    if (r.empty() || r == "@idle") return;

    bool done = false;
    std::string text;
    if (r.compare(0, 6, "@text:") == 0) {
        text = r.substr(6);
    } else if (r.compare(0, 6, "@done:") == 0) {
        done = true;
        text = r.substr(6);
    } else {
        return;
    }

    const std::vector<size_t> oldOfs = utf8CodepointOffsets(g_lastInputText);
    const std::vector<size_t> newOfs = utf8CodepointOffsets(text);
    const size_t oldCount = oldOfs.size() - 1;
    const size_t newCount = newOfs.size() - 1;

    size_t common = 0;
    while (common < oldCount && common < newCount) {
        const size_t o = oldOfs[common], n = newOfs[common];
        const size_t oLen = oldOfs[common + 1] - o;
        const size_t nLen = newOfs[common + 1] - n;
        if (oLen == nLen && g_lastInputText.compare(o, oLen, text, n, nLen) == 0) {
            ++common;
        } else {
            break;
        }
    }

    if (g_keyCb) {
        for (size_t i = oldCount; i > common; --i)
            g_keyCb(g_window, GLFW_KEY_BACKSPACE, GLFW_PRESS, 0, 0);
    }
    if (g_charCb) {
        for (size_t i = common; i < newCount; ++i)
            g_charCb(g_window, utf8DecodeAt(text, newOfs[i]));
    }
    if (done && g_keyCb)
        g_keyCb(g_window, GLFW_KEY_ENTER, GLFW_PRESS, 0, 0);

    g_lastInputText = text;
}

bool pfCanRender() {
    return g_eglDisplay != EGL_NO_DISPLAY
        && g_eglSurface != EGL_NO_SURFACE
        && g_eglContext != EGL_NO_CONTEXT;
}

bool pfIsFocused() {
    return g_appFocused.load();
}

bool pfConsumeFocusLost() {
    return g_focusLostPending.exchange(false);
}

// ============================================================
// 入口
// ============================================================

static void handleAppCmd(android_app* app, int32_t cmd) {
    switch (cmd) {
        case APP_CMD_INIT_WINDOW:
            if (app->window) {
                LOGI("APP_CMD_INIT_WINDOW");
                initEGL(app->window);
                updateSizeFromWindow();
            }
            break;
        case APP_CMD_TERM_WINDOW:
            LOGI("APP_CMD_TERM_WINDOW（表面销毁，暂停绘制）");
            destroyEGLSurface();
            break;
        case APP_CMD_PAUSE:
            LOGI("APP_CMD_PAUSE（失去前台，游戏侧应暂停/冻结）");
            // 响铃、下拉状态栏、切到别的 App 都会走 PAUSE
            if (g_appFocused.exchange(false)) g_focusLostPending.store(true);
            break;
        case APP_CMD_RESUME:
            LOGI("APP_CMD_RESUME（回到前台）");
            g_appFocused.store(true);
            break;
        case APP_CMD_WINDOW_RESIZED:
        case APP_CMD_CONTENT_RECT_CHANGED:
        case APP_CMD_CONFIG_CHANGED:
            updateSizeFromWindow();
            break;
        case APP_CMD_GAINED_FOCUS:
            LOGI("APP_CMD_GAINED_FOCUS");
            g_appFocused.store(true);
            break;
        case APP_CMD_LOST_FOCUS:
            LOGI("APP_CMD_LOST_FOCUS（输入焦点被夺走）");
            if (g_appFocused.exchange(false)) g_focusLostPending.store(true);
            break;
        case APP_CMD_DESTROY:
            g_shouldClose = true;
            break;
        default:
            break;
    }
}


// ------------------------------------------------------------
// stdout/stderr -> logcat
// native_app_glue 不会重定向标准流，而游戏里到处用 std::cerr 输出诊断，
// 不接过来的话 Android 上等于黑盒。这里用管道 + 读线程转发。
// ------------------------------------------------------------
static void startStdioToLogcat() {
    static bool started = false;
    if (started) return;
    started = true;

    // 真机上没法 adb 时，日志要能从文件管理器里捞出来：
    // 同时写一份到外部私有目录（Android/data/com.phiturbo/files/phiturbo.log）
    const std::string logPath = callJavaString("logFile", "");
    FILE* logFile = nullptr;
    if (!logPath.empty()) {
        struct stat st;
        if (stat(logPath.c_str(), &st) == 0 && st.st_size > 4 * 1024 * 1024) {
            remove(logPath.c_str());     // 超过 4MB 就重来，别无限长
        }
        logFile = fopen(logPath.c_str(), "ab");
        if (logFile) {
            fprintf(logFile, "\n===== PhiTurbo 启动 =====\n");
            fflush(logFile);
        }
    }

    int fds[2];
    if (pipe(fds) != 0) return;

    dup2(fds[1], STDOUT_FILENO);
    dup2(fds[1], STDERR_FILENO);
    close(fds[1]);

    std::thread([fd = fds[0], logFile]() {
        std::string pending;
        char buf[1024];
        for (;;) {
            ssize_t n = read(fd, buf, sizeof(buf) - 1);
            if (n <= 0) break;
            buf[n] = 0;
            pending += buf;
            size_t pos;
            while ((pos = pending.find('\n')) != std::string::npos) {
                std::string line = pending.substr(0, pos);
                pending.erase(0, pos + 1);
                if (!line.empty()) {
                    __android_log_print(ANDROID_LOG_INFO, "PhiTurbo", "%s", line.c_str());
                    if (logFile) { fprintf(logFile, "%s\n", line.c_str()); fflush(logFile); }
                }
            }
        }
        if (logFile) fclose(logFile);
    }).detach();
}

void android_main(struct android_app* app) {
    g_app = app;
    app->onAppCmd = handleAppCmd;
    app->onInputEvent = handleInput;

    app->activity->vm->GetEnv((void**)&g_vm, JNI_VERSION_1_6);
    g_vm = app->activity->vm;

    // 等到窗口就绪
    while (!app->window && !app->destroyRequested) {
        int events = 0;
        struct android_poll_source* source = nullptr;
        const int timeout = -1;
        if (ALooper_pollOnce(timeout, nullptr, &events, (void**)&source) >= 0) {
            if (source) source->process(app, source);
        }
    }

    startStdioToLogcat();

    prepareAssets();
    LOGI("assets root: %s", g_assetRoot.c_str());

    if (!app->window) {
        LOGE("没有窗口，退出");
        return;
    }
    if (!initEGL(app->window)) {
        LOGE("EGL 初始化失败，退出");
        return;
    }
    updateSizeFromWindow();

    // 游戏主循环（同一份 PhiTurbo.cpp，桌面端由 main() 调用）
    phiMain();

    glfwTerminate();
}
