#pragma once

// ============================================================
// 移动端 GLFW 子集
// ------------------------------------------------------------
// GLFW 官方不支持 Android/iOS，但游戏代码已经按 glfw 的调用形式写好了。
// 这里只实现用到的 19 个函数与若干常量，签名保持一致，
// 底层换成 EGL(Android) / UIKit+EAGL(iOS)。
//   触屏 → 光标位置 + 左键按下，鼠标模型不用改。
// ============================================================

#include "platform_defs.h"

typedef struct GLFWwindow GLFWwindow;

// ---- 输入状态 ----
#define GLFW_RELEASE 0
#define GLFW_PRESS   1
#define GLFW_REPEAT  2

#define GLFW_MOUSE_BUTTON_LEFT   0
#define GLFW_MOUSE_BUTTON_RIGHT  1
#define GLFW_MOUSE_BUTTON_MIDDLE 2

#define GLFW_KEY_SPACE        32
#define GLFW_KEY_ESCAPE       256
#define GLFW_KEY_ENTER        257
#define GLFW_KEY_BACKSPACE    259
#define GLFW_KEY_LEFT         263
#define GLFW_KEY_RIGHT        262
#define GLFW_KEY_F7           298
#define GLFW_KEY_F9           300
#define GLFW_KEY_F10          301
#define GLFW_KEY_F12          303
#define GLFW_KEY_KP_ENTER     335
#define GLFW_KEY_LEFT_SHIFT   340
#define GLFW_KEY_RIGHT_SHIFT  344

// ---- 窗口提示（移动端基本都是空操作，保留以便代码原样编译）----
#define GLFW_STENCIL_BITS            0x0002100A
#define GLFW_DEPTH_BITS              0x0002100C
#define GLFW_SAMPLES                 0x0002100D
#define GLFW_CONTEXT_VERSION_MAJOR   0x00022002
#define GLFW_CONTEXT_VERSION_MINOR   0x00022003
#define GLFW_OPENGL_FORWARD_COMPAT   0x00022006
#define GLFW_OPENGL_PROFILE          0x00022008
#define GLFW_OPENGL_CORE_PROFILE     0x00032001

typedef void (*GLFWframebuffersizefun)(GLFWwindow*, int, int);
typedef void (*GLFWcursorposfun)(GLFWwindow*, double, double);
typedef void (*GLFWmousebuttonfun)(GLFWwindow*, int, int, int);
typedef void (*GLFWcharfun)(GLFWwindow*, unsigned int);
typedef void (*GLFWkeyfun)(GLFWwindow*, int, int, int, int);

// ---- 生命周期 ----
int  glfwInit(void);
void glfwTerminate(void);
void glfwWindowHint(int hint, int value);
GLFWwindow* glfwCreateWindow(int width, int height, const char* title,
                             void* monitor, void* share);
void glfwDestroyWindow(GLFWwindow* window);
void glfwMakeContextCurrent(GLFWwindow* window);
GLFWwindow* glfwGetCurrentContext(void);

// ---- 主循环 ----
void glfwSwapBuffers(GLFWwindow* window);
void glfwPollEvents(void);
int  glfwWindowShouldClose(GLFWwindow* window);
void glfwSetWindowShouldClose(GLFWwindow* window, int value);
double glfwGetTime(void);

// ---- 输入与尺寸 ----
void glfwGetFramebufferSize(GLFWwindow* window, int* w, int* h);
void glfwGetCursorPos(GLFWwindow* window, double* x, double* y);
int  glfwGetMouseButton(GLFWwindow* window, int button);
int  glfwGetKey(GLFWwindow* window, int key);
int  glfwGetWindowAttrib(GLFWwindow* window, int attrib);

void glfwSetFramebufferSizeCallback(GLFWwindow* window, GLFWframebuffersizefun cb);
void glfwSetCursorPosCallback(GLFWwindow* window, GLFWcursorposfun cb);
void glfwSetMouseButtonCallback(GLFWwindow* window, GLFWmousebuttonfun cb);
// 移动端软键盘输入经 pfPollTextInput 转成这两个回调，业务代码与桌面共用
void glfwSetCharCallback(GLFWwindow* window, GLFWcharfun cb);
void glfwSetKeyCallback(GLFWwindow* window, GLFWkeyfun cb);
