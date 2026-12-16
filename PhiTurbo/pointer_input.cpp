// ============================================================
// 跨平台多点输入事件队列实现
// ============================================================

#include "pointer_input.h"

#include <vector>
#include <mutex>
#include <cstddef>

namespace {

std::vector<PhiPointerEvent> g_pointerQueue;
std::mutex g_pointerMutex;   // iOS 上触摸回调在 UIKit 主线程、消费在游戏线程

#if !PHI_PLATFORM_MOBILE
struct DesktopPointer {
    bool  down = false;
    float x = 0.0f, y = 0.0f;
};
DesktopPointer g_desktopPointers[3];   // 左 / 右 / 中
#endif

}  // namespace

// 队列上限：主流手机 120/240Hz 采样 + 多指时，一帧内的事件数也远低于此值。
// MOVE 会按指针合帧，DOWN/UP 一律不丢（丢了就会残留"按住"的槽位）。
static const size_t PHI_POINTER_QUEUE_MAX = 256;

static void eraseOldestMove(std::vector<PhiPointerEvent>& q) {
    for (size_t i = 0; i < q.size(); ++i) {
        if (q[i].action == PHI_POINTER_MOVE) {
            q.erase(q.begin() + (std::ptrdiff_t)i);
            return;
        }
    }
}

void pfPushPointer(int id, int action, float x, float y) {
    if (id < 0 || id >= PHI_MAX_POINTERS * 64) return;   // 只挡明显非法值
    std::lock_guard<std::mutex> lock(g_pointerMutex);

    // 同一根手指在一帧（两次 poll 之间）内的 MOVE 只保留最后的位置。
    // 判定层关心的是最新坐标；高频采样下逐条入队会淹没队列、把 DOWN/UP 挤掉，
    // 而且同帧多条 MOVE 之间的 deltaTime 接近 0，会把 flick 速度算成无穷大。
    if (action == PHI_POINTER_MOVE) {
        for (size_t i = g_pointerQueue.size(); i-- > 0;) {
            const PhiPointerEvent& e = g_pointerQueue[i];
            if (e.id != id) continue;
            if (e.action == PHI_POINTER_MOVE) {
                g_pointerQueue[i].x = x;
                g_pointerQueue[i].y = y;
                return;
            }
            // 倒着先撞见 DOWN/UP：说明 id 已被复用成新手势，
            // 不能跨手势把坐标合并到旧 MOVE 上，直接追加
            break;
        }
    }

    if (g_pointerQueue.size() >= PHI_POINTER_QUEUE_MAX) {
        if (action == PHI_POINTER_MOVE) return;
        // 关键事件优先：腾掉最旧的一条 MOVE 给 DOWN/UP 让位
        eraseOldestMove(g_pointerQueue);
        if (g_pointerQueue.size() >= PHI_POINTER_QUEUE_MAX) return;
    }

    PhiPointerEvent e;
    e.id = id;
    e.action = action;
    e.x = x;
    e.y = y;
    g_pointerQueue.push_back(e);
}

int pfPollPointers(PhiPointerEvent* out, int maxCount) {
    std::lock_guard<std::mutex> lock(g_pointerMutex);
    if (!out || maxCount <= 0) {
        g_pointerQueue.clear();
        return 0;
    }
    int n = (int)g_pointerQueue.size();
    if (n > maxCount) n = maxCount;
    for (int i = 0; i < n; ++i) out[i] = g_pointerQueue[i];
    // 只删掉已取走的事件，超出的留到下一帧，绝不静默丢弃（尤其是 UP）
    g_pointerQueue.erase(g_pointerQueue.begin(),
                         g_pointerQueue.begin() + (std::ptrdiff_t)n);
    return n;
}

void pfResetPointers() {
    std::lock_guard<std::mutex> lock(g_pointerMutex);
    g_pointerQueue.clear();
#if !PHI_PLATFORM_MOBILE
    for (DesktopPointer& p : g_desktopPointers) p.down = false;
#endif
}

#if !PHI_PLATFORM_MOBILE

void pfGlfwMouseButton(int button, int action, double x, double y) {
    int pid = -1;
    switch (button) {
        case PHI_POINTER_ID_LEFT:   pid = PHI_POINTER_ID_LEFT;   break;
        case PHI_POINTER_ID_RIGHT:  pid = PHI_POINTER_ID_RIGHT;  break;
        case PHI_POINTER_ID_MIDDLE: pid = PHI_POINTER_ID_MIDDLE; break;
        default: return;   // 侧键之类不参与判定
    }

    DesktopPointer& p = g_desktopPointers[pid];
    p.x = (float)x;
    p.y = (float)y;
    if (action == 1 /* GLFW_PRESS */) {
        if (p.down) return;          // 重复 PRESS 忽略
        p.down = true;
        pfPushPointer(pid, PHI_POINTER_DOWN, p.x, p.y);
    } else {
        if (!p.down) return;
        p.down = false;
        pfPushPointer(pid, PHI_POINTER_UP, p.x, p.y);
    }
}

void pfGlfwCursorPos(double x, double y) {
    for (int pid = 0; pid < 3; ++pid) {
        DesktopPointer& p = g_desktopPointers[pid];
        if (!p.down) continue;
        p.x = (float)x;
        p.y = (float)y;
        pfPushPointer(pid, PHI_POINTER_MOVE, p.x, p.y);
    }
}

#endif  // !PHI_PLATFORM_MOBILE
