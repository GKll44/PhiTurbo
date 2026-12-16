#pragma once

#include "chart_parser.h"

// 总时长 = BEFORE_TIME + TRANSITION_TIME + WAIT_TIME
extern const float LOADING_TOTAL_TIME;

// 进入加载界面，chart 引用必须在加载期间保持有效
void startLoadingScreen(const Chart& chart);

// 每帧调用，累计时间
void updateLoadingScreen(float deltaTime);

// 加载界面是否播放完毕（可以进入游戏）
bool isLoadingScreenComplete();

// 渲染加载界面（内部自动处理屏幕空间）
void renderLoadingScreen();
