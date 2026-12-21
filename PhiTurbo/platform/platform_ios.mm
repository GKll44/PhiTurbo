// ============================================================
// iOS 端实现
//   - UIKit + EAGL(OpenGL ES 3) 渲染到 CAEAGLLayer
//   - 游戏主循环跑在独立线程：UIKit 主线程负责事件，二者通过共享状态通信
//   - 触屏 → 光标位置 + 左键按下，与 Android 端保持同一套输入模型
//   - 资源直接从 app bundle 读取（mainBundle 目录即工作目录）
//
//   注意：本文件需要在 macOS + Xcode 上编译。Windows 上无法验证。
// ============================================================

#include "platform.h"
#include "pointer_input.h"
#include "glfw_compat.h"
#include "gfx/gl_ff.h"

#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#import <OpenGLES/EAGL.h>
#import <OpenGLES/ES3/gl.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <unistd.h>
#include <atomic>

int phiMain();

// ============================================================
// 共享状态
// ============================================================

namespace {

struct IOSWindow { int dummy = 0; };

IOSWindow g_windowObj;
GLFWwindow* g_window = reinterpret_cast<GLFWwindow*>(&g_windowObj);

std::atomic<bool> g_shouldClose(false);
std::atomic<bool> g_surfaceReady(false);
// 前台焦点：来电 / 下拉状态栏 / 切后台会夺走焦点（生命周期回调在 UIKit 主线程，
// 游戏主循环在独立线程，必须用原子）。
std::atomic<bool> g_appFocused(true);
std::atomic<bool> g_focusLostPending(false);

int g_width = 0;
int g_height = 0;

double g_mouseX = 0.0, g_mouseY = 0.0;
bool   g_mouseDown = false;
int    g_hintSamples = 0;

GLFWframebuffersizefun g_sizeCb = nullptr;
GLFWcursorposfun       g_cursorCb = nullptr;
GLFWmousebuttonfun     g_buttonCb = nullptr;

EAGLContext* g_context = nil;
GLuint g_fbo = 0, g_colorRbo = 0, g_depthRbo = 0;
std::string g_assetRoot, g_writableRoot;

double nowSeconds() {
    using namespace std::chrono;
    static const steady_clock::time_point t0 = steady_clock::now();
    return duration<double>(steady_clock::now() - t0).count();
}

}  // namespace

// ============================================================
// 视图
// ============================================================

@interface PhiGLView : UIView
@end

@implementation PhiGLView

+ (Class)layerClass { return [CAEAGLLayer class]; }

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        CAEAGLLayer* layer = (CAEAGLLayer*)self.layer;
        layer.opaque = YES;
        layer.drawableProperties = @{
            kEAGLDrawablePropertyRetainedBacking: @NO,
            kEAGLDrawablePropertyColorFormat: kEAGLColorFormatRGBA8
        };
        self.multipleTouchEnabled = YES;
        g_context = [[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES3];
        if (!g_context) {
            NSLog(@"[PhiTurbo] 无法创建 GLES3 上下文");
        }
    }
    return self;
}

- (void)layoutSubviews {
    [super layoutSubviews];
    const CGFloat scale = self.contentScaleFactor;
    const int w = (int)(self.bounds.size.width * scale);
    const int h = (int)(self.bounds.size.height * scale);
    if (w == g_width && h == g_height) return;

    g_width = w;
    g_height = h;
    g_surfaceReady = false;

    // 渲染线程没起来之前，先占住上下文建好帧缓冲
    if (g_context) {
        [EAGLContext setCurrentContext:g_context];
        if (g_fbo == 0) glGenFramebuffers(1, &g_fbo);
        if (g_colorRbo == 0) glGenRenderbuffers(1, &g_colorRbo);
        if (g_depthRbo == 0) glGenRenderbuffers(1, &g_depthRbo);

        glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);

        glBindRenderbuffer(GL_RENDERBUFFER, g_colorRbo);
        [g_context renderbufferStorage:GL_RENDERBUFFER fromDrawable:(CAEAGLLayer*)self.layer];
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_colorRbo);

        glBindRenderbuffer(GL_RENDERBUFFER, g_depthRbo);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g_depthRbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g_depthRbo);

        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE) {
            NSLog(@"[PhiTurbo] 帧缓冲不完整: 0x%x", status);
        }
        g_surfaceReady = true;
    }

    if (g_sizeCb) g_sizeCb(g_window, w, h);
}

// ---- 触摸 → 多指针 ----
// 每根 UITouch 用固定槽位当 id，独立上报；第一根手指同时驱动旧的 UI 通道。

static void* g_iosTouches[PHI_MAX_POINTERS] = {0};
static int   g_iosUiPointerId = -1;

static int iosPointerId(UITouch* t, bool acquire) {
    void* key = (void*)t;
    for (int i = 0; i < PHI_MAX_POINTERS; ++i) {
        if (g_iosTouches[i] == key) return i;
    }
    if (!acquire) return -1;
    for (int i = 0; i < PHI_MAX_POINTERS; ++i) {
        if (!g_iosTouches[i]) { g_iosTouches[i] = key; return i; }
    }
    return -1;
}

static void iosReleaseTouch(UITouch* t) {
    void* key = (void*)t;
    for (int i = 0; i < PHI_MAX_POINTERS; ++i) {
        if (g_iosTouches[i] == key) { g_iosTouches[i] = nullptr; break; }
    }
}

- (void)sendCursor:(CGPoint)p {
    const CGFloat scale = self.contentScaleFactor;
    g_mouseX = p.x * scale;
    g_mouseY = p.y * scale;
    if (g_cursorCb) g_cursorCb(g_window, g_mouseX, g_mouseY);
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    const CGFloat scale = self.contentScaleFactor;
    for (UITouch* t in touches) {
        const int pid = iosPointerId(t, true);
        if (pid < 0) continue;
        const CGPoint p = [t locationInView:self];
        const float x = (float)(p.x * scale), y = (float)(p.y * scale);
        pfPushPointer(pid, PHI_POINTER_DOWN, x, y);
        if (g_iosUiPointerId < 0) {
            g_iosUiPointerId = pid;
            [self sendCursor:p];
            g_mouseDown = true;
            if (g_buttonCb) g_buttonCb(g_window, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
        }
    }
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    const CGFloat scale = self.contentScaleFactor;
    for (UITouch* t in touches) {
        const int pid = iosPointerId(t, false);
        if (pid < 0) continue;
        const CGPoint p = [t locationInView:self];
        pfPushPointer(pid, PHI_POINTER_MOVE, (float)(p.x * scale), (float)(p.y * scale));
        if (pid == g_iosUiPointerId) [self sendCursor:p];
    }
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    const CGFloat scale = self.contentScaleFactor;
    for (UITouch* t in touches) {
        const int pid = iosPointerId(t, false);
        if (pid < 0) continue;
        const CGPoint p = [t locationInView:self];
        pfPushPointer(pid, PHI_POINTER_UP, (float)(p.x * scale), (float)(p.y * scale));
        if (pid == g_iosUiPointerId) {
            g_iosUiPointerId = -1;
            g_mouseDown = false;
            if (g_buttonCb) g_buttonCb(g_window, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
        }
        iosReleaseTouch(t);
    }
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    for (UITouch* t in touches) {
        const int pid = iosPointerId(t, false);
        if (pid >= 0) pfPushPointer(pid, PHI_POINTER_UP, g_mouseX, g_mouseY);
        if (pid == g_iosUiPointerId) {
            g_iosUiPointerId = -1;
            g_mouseDown = false;
            if (g_buttonCb) g_buttonCb(g_window, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
        }
        iosReleaseTouch(t);
    }
}

@end

// ============================================================
// 应用入口
// ============================================================

@interface PhiAppDelegate : UIResponder <UIApplicationDelegate>
@property (nonatomic, strong) UIWindow* window;
@property (nonatomic, strong) PhiGLView* glView;
@property (nonatomic, strong) CADisplayLink* displayLink;
@end

@implementation PhiAppDelegate

- (BOOL)application:(UIApplication*)app didFinishLaunchingWithOptions:(NSDictionary*)options {
    const CGRect bounds = [UIScreen mainScreen].bounds;
    self.window = [[UIWindow alloc] initWithFrame:bounds];
    self.glView = [[PhiGLView alloc] initWithFrame:bounds];
    self.window.rootViewController = [UIViewController new];
    [self.window.rootViewController.view addSubview:self.glView];
    [self.window makeKeyAndVisible];

    // 游戏里到处是 "assets/xxx" 这种相对路径，把工作目录切到 bundle 根
    chdir([[[NSBundle mainBundle] bundlePath] UTF8String]);

    // 游戏主循环放到独立线程，避免阻塞 UIKit 事件
    std::thread([] {
        // 等第一帧准备好
        while (!g_surfaceReady.load() && !g_shouldClose.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (g_context) [EAGLContext setCurrentContext:g_context];
        phiMain();
        g_shouldClose = true;
    }).detach();

    return YES;
}

// 来电 / 拉下状态栏 / 切到别的 App：都会先 resignActive，游戏侧据此暂停或冻结
- (void)applicationWillResignActive:(UIApplication*)app {
    (void)app;
    if (g_appFocused.exchange(false)) g_focusLostPending.store(true);
}
- (void)applicationDidBecomeActive:(UIApplication*)app {
    (void)app;
    g_appFocused.store(true);
}
- (void)applicationDidEnterBackground:(UIApplication*)app {
    (void)app;
    if (g_appFocused.exchange(false)) g_focusLostPending.store(true);
}
- (void)applicationWillTerminate:(UIApplication*)app { g_shouldClose = true; }

@end

int main(int argc, char* argv[]) {
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass([PhiAppDelegate class]));
    }
}

// ============================================================
// glfw 子集
// ============================================================

int glfwInit(void) { return 1; }

void glfwTerminate(void) {}

void glfwWindowHint(int hint, int value) {
    if (hint == GLFW_SAMPLES) g_hintSamples = value;
}

GLFWwindow* glfwCreateWindow(int w, int h, const char* title, void* monitor, void* share) {
    (void)w; (void)h; (void)title; (void)monitor; (void)share;
    if (!g_context) return nullptr;
    [EAGLContext setCurrentContext:g_context];
    if (g_fbo != 0) glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    return g_window;
}

void glfwDestroyWindow(GLFWwindow* window) { (void)window; }

void glfwMakeContextCurrent(GLFWwindow* window) {
    (void)window;
    if (g_context) [EAGLContext setCurrentContext:g_context];
}

GLFWwindow* glfwGetCurrentContext(void) { return g_window; }

void glfwSwapBuffers(GLFWwindow* window) {
    (void)window;
    if (!g_context) return;
    glBindRenderbuffer(GL_RENDERBUFFER, g_colorRbo);
    [g_context presentRenderbuffer:GL_RENDERBUFFER];
}

void glfwPollEvents(void) { /* 事件由 UIKit 主线程投递 */ }

int glfwWindowShouldClose(GLFWwindow* window) {
    (void)window;
    return g_shouldClose.load() ? 1 : 0;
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
    return GLFW_RELEASE;
}

int glfwGetWindowAttrib(GLFWwindow* window, int attrib) {
    (void)window;
    if (attrib == GLFW_SAMPLES) return 0;   // iOS 上靠 glGetIntegerv(GL_SAMPLES) 查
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

// ============================================================
// platform.h
// ============================================================

double pfTime() { return nowSeconds(); }

std::string pfAssetRoot() {
    if (g_assetRoot.empty()) {
        NSString* root = [[NSBundle mainBundle] resourcePath];
        if (root) g_assetRoot = [root UTF8String];
    }
    return g_assetRoot;
}

std::string pfWritableRoot() {
    if (g_writableRoot.empty()) {
        NSArray* paths = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES);
        if (paths.count > 0) g_writableRoot = [[paths firstObject] UTF8String];
    }
    return g_writableRoot.empty() ? pfAssetRoot() : g_writableRoot;
}

bool pfIsFocused() {
    return g_appFocused.load();
}

bool pfConsumeFocusLost() {
    return g_focusLostPending.exchange(false);
}

std::string pfAssetPath(const char* rel) {
    if (!rel || !*rel) return std::string();
    return pfAssetRoot() + "/" + rel;
}

std::string pfOpenFileDialog(const char* title, const char* filter) {
    // UIDocumentPicker 是异步 UI，需要主线程序列；这里留空，
    // 谱面通过 iTunes 文件共享 / 应用内目录导入
    (void)title; (void)filter;
    return std::string();
}

std::string pfSelectFolderDialog(const char* title) {
    (void)title;
    return std::string();
}

std::string pfMaterializePicked(const std::string& picked) { return picked; }
