#pragma once

// ============================================================
// 结算页面
// ============================================================

// 结算界面底部按钮
enum ResultButton {
    RESULT_BTN_NONE = 0,
    RESULT_BTN_RETRY,
    RESULT_BTN_PROCEED
};

void initResultScreen();        // 在 main 里加载贴图后调用
void cleanupResultScreen();     // 退出前调用
void startResultScreen();       // 进入结算时调用（重置动画计时）
void renderResultScreen();      // 绘制结算界面

// 底部按钮点击检测
//   mouseX / mouseY 为 GLFW 光标像素坐标，其中 mouseY 已翻转为自下而上
//   （与 main.cpp 的 mouseButtonCallback 里的约定一致）
//   返回被点中的按钮；RESULT_BTN_NONE 表示未点中（含按钮入场动画尚未结束）
ResultButton handleResultScreenClick(double mouseX, double mouseY);
