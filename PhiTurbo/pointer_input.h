#pragma once

// ============================================================
// 跨平台多点输入事件队列
// ------------------------------------------------------------
// 桌面：左键 / 右键 / 中键 → 3 个独立指针（各有自己的坐标）
// Android / iOS：每根手指 → 一个指针，id 用系统给的稳定 pointerId
//
// 事件先入队、由游戏主循环统一消费，避免在输入回调里直接跑判定：
// 回调里做的事越少，native_app_glue 越快 finishInputEvent。
// 坐标统一为「窗口像素、左上角为原点」。
// ============================================================

#include "platform/platform_defs.h"

#define PHI_MAX_POINTERS 16

enum {
    PHI_POINTER_UP   = 0,
    PHI_POINTER_DOWN = 1,
    PHI_POINTER_MOVE = 2
};

// 桌面按键 → 指针 id（GLFW 的 button 编号正好是 0/1/2）
#define PHI_POINTER_ID_LEFT   0
#define PHI_POINTER_ID_RIGHT  1
#define PHI_POINTER_ID_MIDDLE 2

struct PhiPointerEvent {
    int   id;       // 稳定 id
    int   action;   // PHI_POINTER_*
    float x, y;     // 屏幕像素，左上为原点
};

// 入队（平台层输入回调调用）；生产/消费跨线程，内部加锁。
// MOVE 按指针合帧（同帧只留最后位置），DOWN/UP 永不丢弃
void pfPushPointer(int id, int action, float x, float y);
// 取出并移除已消费的事件（游戏主循环每帧调一次），超出的留到下一帧，返回事件数
int  pfPollPointers(PhiPointerEvent* out, int maxCount);
// 切谱面 / 回到开始界面时清掉残留按下状态
void pfResetPointers();

#if !PHI_PLATFORM_MOBILE
// 桌面专用：把 GLFW 鼠标事件翻译成多指针。
// 每个按键记住自己的按下位置；移动时所有按住的指针一起更新
// （一只鼠标只有一个光标，这是能做到的最合理映射）。
void pfGlfwMouseButton(int button, int action, double x, double y);
void pfGlfwCursorPos(double x, double y);
#endif
