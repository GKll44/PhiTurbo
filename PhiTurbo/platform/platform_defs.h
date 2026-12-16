#pragma once

// ============================================================
// 平台判定
//   一处定义，所有移植代码只认这几个宏，不再到处写 #ifdef _WIN32
// ============================================================

#if defined(_WIN32)
#  define PHI_PLATFORM_WINDOWS 1
#elif defined(__ANDROID__)
#  define PHI_PLATFORM_ANDROID 1
#elif defined(__APPLE__)
#  include <TargetConditionals.h>
#  if defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE
#    define PHI_PLATFORM_IOS 1
#  else
#    define PHI_PLATFORM_MACOS 1
#  endif
#else
#  define PHI_PLATFORM_LINUX 1
#endif

#ifndef PHI_PLATFORM_WINDOWS
#  define PHI_PLATFORM_WINDOWS 0
#endif
#ifndef PHI_PLATFORM_ANDROID
#  define PHI_PLATFORM_ANDROID 0
#endif
#ifndef PHI_PLATFORM_IOS
#  define PHI_PLATFORM_IOS 0
#endif
#ifndef PHI_PLATFORM_MACOS
#  define PHI_PLATFORM_MACOS 0
#endif
#ifndef PHI_PLATFORM_LINUX
#  define PHI_PLATFORM_LINUX 0
#endif

// 移动端 = 触摸输入 + GLES
#if PHI_PLATFORM_ANDROID || PHI_PLATFORM_IOS
#  define PHI_PLATFORM_MOBILE 1
#  define PHI_GL_ES 1
#else
#  define PHI_PLATFORM_MOBILE 0
#  define PHI_GL_ES 0
#endif

// Android 的文件选择器是另一个 Activity，必须异步：
// native_app_glue 要等 onInputEvent 返回才给输入事件收尾，
// 回调里一阻塞，系统 5 秒后就会弹「应用无响应」。
#if PHI_PLATFORM_ANDROID
#  define PHI_ASYNC_PICK 1
#else
#  define PHI_ASYNC_PICK 0
#endif
