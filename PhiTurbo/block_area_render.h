#pragma once

// ============================================================
// BlockArea（噪域）渲染 —— Phigros 4.0.0+ 官方元素
// 实现位于 block_area_render.cpp，与 render.cpp 的主渲染管线分开。
// render.h 会包含本头文件，调用方无需改动 include。
// ============================================================

// 预热噪域管线（着色器 / 贴图 / FBO / 首帧遮罩 pass）。
// 必须在有 GL 上下文、且还没开始演奏时调用（加载界面最合适）：
// 否则噪域首次出现的那一帧会一次性编译 5 个 program、解码 5 张 PNG、
// 分配 6 个 FBO 和全屏快照纹理，手机上能明显卡一下。幂等，可每帧调用。
void prepareBlockAreas();

// Disabled 层：官方在判定线 / 音符之前绘制（Background 层）
void renderBlockAreasDisabled();

// Active 层：官方在所有音符 / HUD 之后绘制，
// 折射快照必须赶在任何噪域像素落盘之前抓取
void renderBlockAreas();

// 释放噪域管线持有的 GL 资源（FBO / 纹理 / 着色器 / 贴图）；
// 由 render.cpp 的 cleanupBackgroundBlur() 在退出 / 换谱时调用
void cleanupBlockAreas();
