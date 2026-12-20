#pragma once

#include <cstddef>   // size_t

// ============================================================
// 配置文件
// ============================================================

extern bool Autoplay;

// HOLD 生命周期尾部宽限
static const float HOLD_TAIL_GRACE = 0.5f;

// ---- 窗口 ----
const int DEFAULT_WINDOW_WIDTH  = 800;
const int DEFAULT_WINDOW_HEIGHT = 600;

// ---- 抗锯齿 ----
const int MSAA_SAMPLES = 4;

// ---- 参考分辨率 ----
const int REFERENCE_WIDTH  = 800;
const int REFERENCE_HEIGHT = 600;

// ---- 世界坐标 ----
const float WORLD_WIDTH = 4.0f;

// ---- 演奏区宽高比上限 ----
const float PLAYFIELD_MAX_ASPECT = 16.0f / 9.0f;

// ---- 面板（结算 / 加载）布局尺寸上限 ----
const float PANEL_MAX_ASPECT = 16.0f / 9.0f;
inline float panelLayoutWidth(float W, float H) {
    if (W <= 0.0f || H <= 0.0f) return W > 0.0f ? W : 1.0f;
    const float cap = H * PANEL_MAX_ASPECT;
    return W < cap ? W : cap;
}



// ---- 曲绘模糊 ----
const int COVER_BLUR_DOWNSCALE  = 16;   // 降采样倍数
const int COVER_BLUR_RADIUS     = 6;    // 小图上的 box 半径（像素）
const int COVER_BLUR_ITERATIONS = 4;    // H/V 迭代次数（3 次已非常接近高斯）

// ---- 边条外观 ----
const float PLAYFIELD_BAR_TINT = 0.2f;   // 边条亮度系数，越小越黑

// ---- 判定线 ----
const float LINE_LENGTH_PX = 3456.0f;
const float LINE_WIDTH_PX  = 3.0f;
const float LINE_ANGLE_DEG = 0.0f;
const float LINE_TEXTURE_SCALE = 1.0f;

// ---- 判定线 AP/FC 提示色 ----
const int LINE_HINT_PERFECT_RGB[3] = {255, 236, 159};   // 无 good/bad/miss（AP）
const int LINE_HINT_GOOD_RGB[3]    = {180, 225, 255};   // 有 good 但无 bad/miss（FC）
const int LINE_HINT_OFF_RGB[3]     = {255, 255, 255};   // 提示器关闭 / 已出 bad 或 miss

// ---- Note 类型 ----
const int NOTE_TYPE_TAP   = 1;
const int NOTE_TYPE_DRAG  = 2;
const int NOTE_TYPE_FLICK = 3;
const int NOTE_TYPE_HOLD  = 4;

// ---- Note 尺寸 ----
const float NOTE_WIDTH_PX   = 100.0f;
const float NOTE_HEIGHT_PX  = 7.0f;
const float NOTE_SPEED_PPS  = 300.0f;
const float NOTE_ALPHA      = 0.85f;

// ---- Hold ----
const float HOLD_FX_INTERVAL_SEC = 0.04f;
const int   HOLD_ATLAS[2]    = {50, 50};    // [尾部高度, 头部高度] (像素)
const int   HOLD_ATLAS_MH[2] = {98, 98};   // 多押版本

// ---- 打击特效 ----
static const bool HIT_EFFECTS_ENABLED = true;
const int   FX_COLS         = 6;
const int   FX_ROWS         = 5;
const int   FX_FRAMES       = 30;
const float FX_DURATION     = 0.5f;
const float FX_SIZE_PX      = 140.0f;

// ---- extra.json 全屏特效 ----
static const bool EXTRA_EFFECTS_ENABLED = true;

// ---- 噪域 ----
#define BLOCK_NOISE_DIR "assets/blockarea/"
const float BLOCK_SIMPLE_ALPHA_ACTIVE  = 0.40f;
const float BLOCK_SIMPLE_ALPHA_DISABLED = 0.12f;

// ---- 粒子系统 ----
const int   PARTICLES_PER_HIT       = 4; // 粒子爆出来的数量
const float PARTICLE_LIFE           = 0.5f;
const float PARTICLE_FADE_START     = 0.3f;
const float PARTICLE_FADE_DURATION  = 0.2f;
const float PARTICLE_MIN_SIZE_PX    = 11.0f;
const float PARTICLE_MAX_SIZE_PX    = 13.0f;
const float PARTICLE_SPEED_MIN_PPS  = 100.0f;
const float PARTICLE_SPEED_MAX_PPS  = 350.0f;

const float PARTICLES_INNER_RADIUS  = 40.0f;

// ---- 暂停 ----
// 双击暂停的时间窗
const double PAUSE_DOUBLE_CLICK_SEC = 1.0;

// ---- UI 尺寸 ----
const float UI_FONT_SIZE_PX       = 22.0f;
const float UI_COMBO_NUM_SIZE_PX  = 40.0f;
const float UI_COMBO_LABEL_SIZE_PX = 16.0f;
const float UI_SCORE_SIZE_PX      = 32.0f;
const float UI_TEXT_MARGIN_PX     = 15.0f;
const float UI_COMBO_MARGIN_PX    = 6.0f;
const float UI_PAUSE_SIZE_PX      = 22.0f;

// ---- 故事板(特殊事件)设定 ----
const float EXTENDED_TEXT_SIZE_PX = 24.0f; // 文字事件字号

// ---- 开始界面按钮 ----
const float START_BTN_W_PX        = 200.0f;
const float START_BTN_H_PX        = 60.0f;
const float START_BTN_GAP_PX      = 18.0f;
const float START_BTN_FONT_PX     = 28.0f;

// ---- 开始界面音量滑动条（轨道宽度 = START_BTN_W_PX，与按钮同列）----
const float START_SLIDER_TRACK_H_PX   = 6.0f;    // 长矩形（轨道）高
const float START_SLIDER_KNOB_PX      = 22.0f;   // 正方形（滑块）边长
const float START_SLIDER_TOP_GAP_PX   = 60.0f;   // 按钮组下方 → 第一行轨道中心
const float START_SLIDER_ROW_GAP_PX   = 56.0f;   // 两行轨道中心间距
const float START_SLIDER_LABEL_PX     = 18.0f;   // 标签字号

// ---- 开始界面勾选框（方框边长 = START_SLIDER_KNOB_PX，与滑动条同列）----
const float START_CHECK_TOP_GAP_PX    = 30.0f;   // 最后一行滑动条中心 → 第一行勾选框中心
const float START_CHECK_ROW_GAP_PX    = 34.0f;   // 两行勾选框中心间距
const float START_CHECK_LABEL_GAP_PX  = 10.0f;   // 方框右缘 → 标签左缘

// ---- 开始界面玩家信息条 / 选谱预览 ----
// 整条靠右上角：右段（头像 + 段位 + RKS）尺寸固定，
// 左段名字面板按字长自动伸缩（字号固定，绝不缩放文字）
const float PLAYER_PANEL_H_PX      = 84.0f;   // 信息条基准高（实际乘 PLAYER_PANEL_SCALE）
const float PLAYER_PANEL_SCALE     = 0.8f;    // 整条统一缩小系数（顶缘 / 右缘仍按基础缩放锚定）
const float PLAYER_PANEL_TOP_GAP_PX= 70.0f;   // 窗口顶 → 信息条顶（避开右上角 ResPack）
const float PLAYER_FIXED_W_PX      = 300.0f;  // 右段固定宽（头像 + 段位 + RKS）
const float PLAYER_AVATAR_W_PX     = 150.0f;  // 头像宽（斜切裁剪，内容不变形）
const float PLAYER_NAME_FONT_PX    = 34.0f;   // 名字固定字号
const float PREVIEW_FADE_SEC       = 0.55f;   // 模糊曲绘淡入时长
const float PREVIEW_START_SLIDE_SEC= 0.60f;   // Start 贴图划入时长（easeOutSine，淡入完成后才启动）
const float PREVIEW_START_BTN_W_PX = 160.0f;  // Start 贴图宽（按 256:128 原比例，高 = 宽 / 2）
const int   PLAYER_CLASS_MAX       = 99;      // 课题模式等级：最多两位数 0..99（0 = 关闭）
const float PLAYER_RKS_MAX         = 16.0f;   // RKS 上限
const size_t PLAYER_NAME_MAX_BYTES = 72;      // 玩家名上限（UTF-8 字节）

// ---- 固定时间步 ----
const float FIXED_TIMESTEP = 1.0f / 120.0f;
const int   MAX_UPDATES_PER_FRAME = 10;

// ---- 谱面系统 ----
const float RPE_PIXEL_SCALE = 675.0f;
const float RPE_SPEED_BASE = 80.0f;
const float NOTE_JUDGEMENT_LOOKAHEAD_SEC = 0.5f;
// ---- 判定窗口（与 prpr/src/judge.rs 的 LIMIT_* 保持一致）----
// Perfect+（大 P）：比 Perfect 更严格，但只作为 Perfect 的子分类，
// 不参与准确率/分数口径的额外加权（与 Perfect 同权）。
const float MANUAL_PERFECT_PLUS_WINDOW_SEC = 0.016f;
const float MANUAL_PERFECT_WINDOW_SEC = 0.08f;
const float MANUAL_GOOD_WINDOW_SEC = 0.16f;
const float MANUAL_BAD_WINDOW_SEC = 0.22f;
const float MANUAL_X_DIFF_MAX = 0.21f / (16.0f / 9.0f) * 2.0f;
const float MANUAL_NOTE_WIDTH_RATIO_BASE = 0.13175016f;
const float MANUAL_DISTANCE_FACTOR = 0.2f;

// 晚按补偿（秒）：只对晚按一侧放宽；默认 0 = 与早按完全对称。
const float MANUAL_LATE_LENIENCY_SEC = 0.0f;
// 黄/红键保护：点击是否拦截"更早且至少近 10ms"的 Drag / Flick。
// 官方默认关闭，与 config.rs 的 drag_protect / flick_protect 一致。
const bool  MANUAL_DRAG_PROTECT  = false;
const bool  MANUAL_FLICK_PROTECT = false;
const float MANUAL_CLICK_PROTECTION_GAP_SEC = 0.01f;

// 结算时序统计：偏差分布图与最近命中队列。
const int   MANUAL_HIST_BUCKETS = 21;
const float MANUAL_HIST_MAX_MS  = 200.0f;
const int   MANUAL_MAX_RECENT_HITS = 24;
// 计分协议约定：Miss 按 250ms 的偏差计入 RMS；自动判定的 Drag/Flick 偏差为 0。
const float MANUAL_MISS_TIMING_SEC = 0.25f;

// ---- 判定后视觉 ----
const float JUDGE_FADE_DURATION_SEC = 0.15f;   // miss/bad 淡出时长
const float HOLD_MISS_GHOST_ALPHA    = 0.5f;   // hold miss 半透明系数
const float BAD_NOTE_TINT[3]         = {0.45f, 0.06f, 0.06f};  // bad 深红染色
const float GOOD_FX_RGB[3]           = {0.705f, 0.882f, 1.0f}; // good 特效蓝（对应 resourcePackColorGood）

// ---- 性能优化参数 ----
const int   CHART_PARSER_RESERVE_EVENTS = 4096;     // 事件数组预分配
const int   CHART_PARSER_RESERVE_NOTES  = 100000;    // Note数组预分配
const int   CHART_PARSER_RESERVE_LINES  = 1441;     // 判定线数组预分配
