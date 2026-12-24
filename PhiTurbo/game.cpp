#include "config.h"
#include "easing.h"
#include "game.h"
#include "render.h"
#include "resource_pack.h"
#include <miniaudio.h>
#include <iostream>
#include <cmath>
#include <cfloat>
#include <cstdlib>
#include <cstring>
#include <algorithm>

// ============================================================
// 全局变量
// ============================================================

int windowWidth = DEFAULT_WINDOW_WIDTH;
int windowHeight = DEFAULT_WINDOW_HEIGHT;

float orthoLeft = -2.0f, orthoRight = 2.0f, orthoBottom = -2.0f, orthoTop = 2.0f;
float orthoLeftFull = -2.0f, orthoRightFull = 2.0f;
int playfieldViewportX = 0, playfieldViewportW = DEFAULT_WINDOW_WIDTH;
float pixelsToWorldX = 1.0f;
float pixelsToWorldY = 1.0f;

float uiScale = 1.0f;

GLuint texTap = 0;
GLuint texDrag = 0;
GLuint texFlick = 0;
GLuint texHold = 0;
GLuint texTapMH = 0;
GLuint texDragMH = 0;
GLuint texFlickMH = 0;
GLuint texHoldMH = 0;
GLuint hitFxTexture = 0;
GLuint texPause = 0;
GLuint bgTexture = 0;
GLuint texBack = 0;
GLuint texRestart = 0;
GLuint texResume = 0;
GLuint texProceed = 0;

int texTapW = 0, texTapH = 0;
int texDragW = 0, texDragH = 0;
int texFlickW = 0, texFlickH = 0;
int texHoldW = 0, texHoldH = 0;
int texTapMHW = 0, texTapMHH = 0;
int texDragMHW = 0, texDragMHH = 0;
int texFlickMHW = 0, texFlickMHH = 0;
int texHoldMHW = 0, texHoldMHH = 0;
int texBackW = 0, texBackH = 0;
int texRestartW = 0, texRestartH = 0;
int texResumeW = 0, texResumeH = 0;

float lineAngleRad = 0.0f;
float lineDirX = 1.0f, lineDirY = 0.0f;
float lineNormalX = 0.0f, lineNormalY = 1.0f;

float lineWaveOffsetX = 0.0f;
float lineWaveOffsetY = 0.0f;

std::vector<Note> notes;
std::vector<int> activeNoteIndices;
std::vector<int> activeHitEffectIndices;
static std::vector<int> pendingNoteActivations;
static std::vector<int> mergedActiveNoteIndices;
std::vector<HitEffect> hitEffects;
static std::vector<int> freeHitEffectIndices;

ma_engine audioEngine;
ma_sound bgmSound;
bool bgmSoundInitialized = false;
ma_sound tapSound;
ma_sound dragSound;
ma_sound flickSound;
ma_sound pauseSound;
ma_sound endingSound;
bool endingSoundInitialized = false;

float pauseOverlayAlpha = 0.0f;
float pauseBlurAmount   = 0.0f;
static float countdownStartBlurAmount = 0.0f;

GLuint fontTexture = 0;
CharInfo fontChars[128];
float fontScale = 0.0f;

int comboCount = 0;
int score = 0;
int maxCombo = 0;

int judgeCounts[JUDGE_COUNT] = {};
int earlyCount = 0;
int lateCount  = 0;
ManualJudgeTiming manualJudgeTiming;
ResultData resultData;

// ---- 开始界面勾选框设置 ----
bool Autoplay = true;
bool apFcIndicator = true;
bool doubleHint    = true;

// ---- 玩家信息（谱面预览界面里填写）----
std::string playerName = "Guest";   // 首次运行的默认玩家名，可在开始界面编辑
int         classModeLevel = 3;
float       playerRks = 15.00f;
std::string playerAvatarPath;
GLuint      playerAvatarTexture = 0;
int         playerAvatarW = 0;
int         playerAvatarH = 0;

bool setPlayerAvatar(const std::string& path) {
    if (path.empty()) return false;

    int w = 0, h = 0;
    GLuint tex = loadTexture(path.c_str(), &w, &h);
    if (tex == 0) return false;

    if (playerAvatarTexture != 0) glDeleteTextures(1, &playerAvatarTexture);
    playerAvatarTexture = tex;
    playerAvatarW = w;
    playerAvatarH = h;
    playerAvatarPath = path;
    return true;
}

double accumulator = 0.0;

ChartGameState chartState;
static std::vector<float> lineSpeedIntegralAtCurrentBeat;
static std::vector<float> lineHoldSpeedIntegralAtCurrentBeat;
static std::vector<unsigned char> lineHasHoldNotes;
static float cachedLineSpeedIntegralBeat = 0.0f;
static bool hasCachedLineSpeedIntegralBeat = false;
static const int HIT_SOUND_VOICE_COUNT = 4096;
static ma_sound* hitSoundVoices[3][HIT_SOUND_VOICE_COUNT] = {};
static ma_sound extraHitSoundVoices[3][HIT_SOUND_VOICE_COUNT - 1];
static ma_uint64 hitSoundVoiceBusyUntil[3][HIT_SOUND_VOICE_COUNT] = {};
static int hitSoundVoiceCursor[3] = {0, 0, 0};   // 轮转起点，避免每次从头扫
static ma_uint64 droppedHitSoundCount = 0;
static ma_uint64 chartAudioAnchorFrame = 0;
static double chartAudioAnchorTime = 0.0;
static bool chartAudioTimelineValid = false;

static int getHitSoundIndex(int noteType) {
    switch (noteType) {
        case NOTE_TYPE_DRAG: return 1;
        case NOTE_TYPE_FLICK: return 2;
        default: return 0;
    }
}

static void stopHitSoundVoices() {
    for (int type = 0; type < 3; ++type) {
        for (int i = 0; i < HIT_SOUND_VOICE_COUNT; ++i) {
            ma_sound* sound = hitSoundVoices[type][i];
            if (sound == NULL) continue;
            ma_sound_stop(sound);
            ma_sound_seek_to_pcm_frame(sound, 0);
            hitSoundVoiceBusyUntil[type][i] = 0;
        }
        hitSoundVoiceCursor[type] = 0;
    }

    for (int i = 0; i < chartState.noteCount; ++i) {
        notes[i].hitSoundHandled = false;
    }
}

static bool playHitSoundAtFrame(int noteType, ma_uint64 startFrame) {
    const int type = getHitSoundIndex(noteType);
    const ma_uint64 currentFrame = ma_engine_get_time_in_pcm_frames(&audioEngine);
    ma_sound* sound = NULL;
    int voiceIndex = -1;

    // 从上次分配位置接着找，命中空闲 voice 后游标前移一位。
    // 池内 voice 都是同一份解码数据的副本，谁空闲谁发声，顺序无关。
    const int start = hitSoundVoiceCursor[type];
    for (int n = 0; n < HIT_SOUND_VOICE_COUNT; ++n) {
        const int i = (start + n) % HIT_SOUND_VOICE_COUNT;
        ma_sound* candidate = hitSoundVoices[type][i];
        if (candidate != NULL &&
            currentFrame >= hitSoundVoiceBusyUntil[type][i] &&
            !ma_sound_is_playing(candidate)) {
            sound = candidate;
            voiceIndex = i;
            hitSoundVoiceCursor[type] = (i + 1) % HIT_SOUND_VOICE_COUNT;
            break;
        }
    }

    if (sound == NULL) {
        ++droppedHitSoundCount;
        return false;
    }

    ma_sound_seek_to_pcm_frame(sound, 0);
    // voice 是启动时复制出来的副本，改模板音量传不下去 → 每次发声读当前值
    ma_sound_set_volume(sound, sfxVolume);
    ma_sound_set_start_time_in_pcm_frames(sound, startFrame);
    if (ma_sound_start(sound) != MA_SUCCESS) {
        ++droppedHitSoundCount;
        return false;
    }

    float lengthInSeconds = 0.0f;
    if (ma_sound_get_length_in_seconds(sound, &lengthInSeconds) == MA_SUCCESS &&
        lengthInSeconds > 0.0f) {
        const ma_uint64 durationFrames = (ma_uint64)(
            (double)lengthInSeconds * ma_engine_get_sample_rate(&audioEngine));
        hitSoundVoiceBusyUntil[type][voiceIndex] =
            startFrame + (durationFrames > 0 ? durationFrames : 1);
    } else {
        hitSoundVoiceBusyUntil[type][voiceIndex] = startFrame + 1;
    }
    return true;
}

static bool scheduleChartHitSound(int noteType, double chartTime) {
    if (!chartAudioTimelineValid) return false;
    if (!std::isfinite(chartTime) || !std::isfinite(chartAudioAnchorTime)) {
        return false;
    }
    const ma_uint32 sampleRate = ma_engine_get_sample_rate(&audioEngine);
    const double frameOffset = (chartTime - chartAudioAnchorTime) * sampleRate;
    const ma_uint64 currentFrame = ma_engine_get_time_in_pcm_frames(&audioEngine);
    if (frameOffset < 0.0 || frameOffset > (double)(~(ma_uint64)0 - chartAudioAnchorFrame)) {
        return false;
    }

    const ma_uint64 startFrame =
        chartAudioAnchorFrame + (ma_uint64)(frameOffset + 0.5);
    if (startFrame <= currentFrame) return false;
    playHitSoundAtFrame(noteType, startFrame);
    return true;
}

static void updateLineSpeedIntegrals(float beat) {
    if (hasCachedLineSpeedIntegralBeat && cachedLineSpeedIntegralBeat == beat) return;
    if (lineSpeedIntegralAtCurrentBeat.size() != (size_t)chartState.activeLineCount) {
        lineSpeedIntegralAtCurrentBeat.resize(chartState.activeLineCount);
    }
    if (lineHoldSpeedIntegralAtCurrentBeat.size() !=
        (size_t)chartState.activeLineCount) {
        lineHoldSpeedIntegralAtCurrentBeat.resize(chartState.activeLineCount);
    }
    const Chart& chart = chartState.currentChart;
    for (int i = 0; i < chartState.activeLineCount; ++i) {
        const JudgeLine& line = chart.judgeLines[i];
        lineSpeedIntegralAtCurrentBeat[i] = line.integralSpeed(0.0f, beat, chart);
        if (i >= (int)lineHasHoldNotes.size() || !lineHasHoldNotes[i] ||
            chartState.maxAllowedBeat <= 0.0f) {
            lineHoldSpeedIntegralAtCurrentBeat[i] =
                lineSpeedIntegralAtCurrentBeat[i];
        } else {
            lineHoldSpeedIntegralAtCurrentBeat[i] = line.integralHoldSpeed(
                0.0f, beat, true, chart);
        }
    }
    cachedLineSpeedIntegralBeat = beat;
    hasCachedLineSpeedIntegralBeat = true;
}

float getCurrentHoldSpeedIntegral(int judgeLineIdx) {
    if (judgeLineIdx < 0 ||
        judgeLineIdx >= (int)lineHoldSpeedIntegralAtCurrentBeat.size()) {
        return 0.0f;
    }
    return lineHoldSpeedIntegralAtCurrentBeat[judgeLineIdx];
}

PauseState pauseState = PAUSE_NONE;
double pauseStartTime = 0.0;
double lastPauseClickTime = 0.0;
int countdownNumber = 3;
double countdownStartTime = 0.0;
float chartTimeBeforePause = 0.0;

int bgTextureW = 0;
int bgTextureH = 0;

// ============================================================
// 结束过渡效果（UI 收起 / 背景变亮）
// ============================================================
float uiGlobalAlpha = 1.0f;
float backgroundDimAlpha = 0.2f;

// 清单可覆盖的渲染参数，默认值取引擎原本硬编码的那套（见 game.h）
float backgroundDimBase = 0.2f;
float playfieldMaxAspect = PLAYFIELD_MAX_ASPECT;
float lineLengthPx = LINE_LENGTH_PX;

float screenFadeAlpha = 0.0f;   // 全屏黑场遮罩（结算 → 重开）

// ============================================================
// 谱面开场：UI 入场动画
// ============================================================
static const double CHART_INTRO_DURATION = 0.90;   // 入场动画总时长（秒）

bool  chartIntroActive   = false;
float chartIntroProgress = 1.0f;                   // 默认 1 = 无入场动画，UI 直接就位
float judgeLineAnimationScaleX = 1.0f;
static double chartIntroStartTime    = 0.0;
static bool   chartIntroTimerStarted = false;

void beginChartIntro() {
    chartIntroActive       = true;
    chartIntroProgress     = 0.0f;
    judgeLineAnimationScaleX = 0.0f;
    chartIntroTimerStarted = false;
    backgroundDimAlpha     = 0.0f;   // 入场背景从"亮"开始
}

void updateChartIntro() {
    if (!chartIntroActive) return;

    if (!chartIntroTimerStarted) {
        chartIntroStartTime    = glfwGetTime();
        chartIntroTimerStarted = true;
    }

    double t = (glfwGetTime() - chartIntroStartTime) / CHART_INTRO_DURATION;
    if (t >= 1.0) {
        chartIntroProgress = 1.0f;
        chartIntroActive   = false;
        judgeLineAnimationScaleX = 1.0f;
        backgroundDimAlpha = backgroundDimBase;   // 入场结束，恢复到默认暗度
        return;
    }
    if (t < 0.0) t = 0.0;
    chartIntroProgress = (float)t;
    judgeLineAnimationScaleX = applyEasing(chartIntroProgress, EASE_OUT_CUBIC);

    // 入场过程中背景由亮渐暗（与 UI 滑入进度同步，缓动与 UI 保持一致）
    float easedP = applyEasing(chartIntroProgress, EASE_IN_OUT_CUBIC);
    backgroundDimAlpha = backgroundDimBase * easedP;
}

// ============================================================
// 工具函数
// ============================================================

float pxToWorldX(float px) { return px * pixelsToWorldX; }
float pxToWorldY(float px) { return px * pixelsToWorldY; }

// ============================================================
// Note 自适应尺寸
// ------------------------------------------------------------
// 旧做法把 NOTE_WIDTH_PX/REFERENCE_WIDTH 乘在固定的 WORLD_WIDTH 上（世界单位恒定，
// 等价于按屏幕高度缩放），fallback 高度却按 windowWidth/REFERENCE_WIDTH 缩放，
// 两者在极端宽高比下比例会失真：竖屏时音符能占演奏区近一半宽，超宽屏又偏小，
// 而且高度与宽度用的不是同一套基准。
// 新做法统一用 (orthoRight - orthoLeft)（演奏区真实世界宽）作基准：
//   音符宽 = 演奏区宽 * NOTE_WIDTH_PX / REFERENCE_WIDTH，
//   音符高 = 音符宽 * NOTE_HEIGHT_PX / NOTE_WIDTH_PX。
// 于是音符在演奏区里的占比恒等于参考分辨率的 130/800；桌面 800x600 下
// ortho 宽恰好 = WORLD_WIDTH = 4，结果与旧实现逐位一致。
// ============================================================
float noteHalfWidthWorld() {
    return (NOTE_WIDTH_PX / (float)REFERENCE_WIDTH) *
           (orthoRight - orthoLeft) * 0.5f;
}
float noteHalfHeightWorld() {
    return noteHalfWidthWorld() * (NOTE_HEIGHT_PX / NOTE_WIDTH_PX);
}

// ============================================================
// 打击特效 / 粒子自适应尺寸
// ------------------------------------------------------------
// 旧做法：sprite 尺寸按 windowHeight/REFERENCE_HEIGHT 换算（等价于恒定的世界
// 尺寸），粒子点尺寸、扩散半径、初生半径又各自混着 windowHeight 与 ortho 高度，
// 基准不统一：竖屏演奏区很窄，190px 的特效却仍占整个世界高度的大半，粒子也
// 相对演奏区大得离谱；超宽屏则偏小。
// 新做法与 Note 一致，统一用演奏区真实世界宽 (orthoRight - orthoLeft) 作基准：
//   屏幕尺寸 = 参考像素 * playfieldViewportW / REFERENCE_WIDTH，
//   世界尺寸 = 参考像素 * (orthoRight - orthoLeft) / REFERENCE_WIDTH。
// 参考分辨率下演奏区世界宽 = WORLD_WIDTH = 4，比例 = 1，结果与旧实现一致。
// ============================================================
float hitFxWorldScale() {
    return (orthoRight - orthoLeft) / WORLD_WIDTH;
}

float ppsToWorldSpeedY(float pps) { return pps * (orthoTop - orthoBottom) / (float)REFERENCE_HEIGHT; }

float randomFloat(float min, float max) {
    return min + (max - min) * ((float)rand() / (float)RAND_MAX);
}

float easeOut(float t) {
    return 1.0f - (1.0f - t) * (1.0f - t);
}

void updateLineVectors() {
    lineAngleRad = LINE_ANGLE_DEG * 3.14159265359f / 180.0f;
    lineDirX = cosf(lineAngleRad);
    lineDirY = sinf(lineAngleRad);
    lineNormalX = -sinf(lineAngleRad);
    lineNormalY = cosf(lineAngleRad);
}

int randomNoteType() {
    int r = rand() % 10;
    if (r < 3) return NOTE_TYPE_TAP;
    if (r < 5) return NOTE_TYPE_DRAG;
    if (r < 7) return NOTE_TYPE_FLICK;
    return NOTE_TYPE_HOLD;
}

void updateUIScale() {
    uiScale = (float)windowHeight / (float)REFERENCE_HEIGHT;
}

float scaled(float pxValue) {
    return pxValue * uiScale;
}

// ============================================================
// RPE坐标转换
// ============================================================

float rpeToWorldX(float rpeX) {
    float worldHalfW = (orthoRight - orthoLeft) * 0.5f;
    return (rpeX / RPE_PIXEL_SCALE) * worldHalfW;
}

float rpeToWorldY(float rpeY) {
    float worldHalfH = (orthoTop - orthoBottom) * 0.5f;
    return (rpeY / (RPE_PIXEL_SCALE * (2.0f / 3.0f))) * worldHalfH;
}

// ============================================================
// 角度向量更新
// ============================================================

static void updateLineVectorsForAngle(float angleDeg, float& outDirX, float& outDirY, float& outNormalX, float& outNormalY) {
    float rad = -angleDeg * 3.14159265359f / 180.0f;
    outDirX = cosf(rad);
    outDirY = sinf(rad);
    outNormalX = -sinf(rad);
    outNormalY = cosf(rad);
}

void getNoteHitPosition(const Note& note, float hitTime,
                        float& outX, float& outY, float* outRotationDeg) {
    const int lineIdx = note.judgeLineIdx;
    if (lineIdx < 0 || lineIdx >= chartState.activeLineCount) {
        outX = 0.0f;
        outY = 0.0f;
        if (outRotationDeg) *outRotationDeg = 0.0f;
        return;
    }

    JudgeLine& line = chartState.currentChart.judgeLines[lineIdx];
    const float hitBeat =
        chartState.currentChart.secondsToTime(hitTime).toFloat();
    const float currentBeat = chartState.currentChart
        .secondsToTime(chartState.chartCurrentTime).toFloat();

    line.resetTrackers();
    line.updateAllEvents(hitBeat);
    const float moveX = line.getMoveX();
    const float moveY = line.getMoveY();
    const float rotate = line.getRotate();

    line.resetTrackers();
    line.updateAllEvents(currentBeat);

    float dirX, dirY, normalX, normalY;
    updateLineVectorsForAngle(rotate, dirX, dirY, normalX, normalY);
    const float noteX = rpeToWorldX(note.activationPosX);
    const float noteYOffset = rpeToWorldY(note.activationYOffset);
    outX = rpeToWorldX(moveX) + noteX * dirX + noteYOffset * normalX;
    outY = rpeToWorldY(moveY) + noteX * dirY + noteYOffset * normalY;
    if (outRotationDeg) *outRotationDeg = rotate;
}

// ============================================================
// BlockArea（噪域）—— 官方 Phigros 4.0.0+ 新增元素
// ============================================================

static float evaluateOfficialEaseRaw(float t, int easeType) {
    t = std::max(0.0f, std::min(1.0f, t));
    if (easeType == 13) return 0.0f;
    if (easeType == 14) return 1.0f;
    if (easeType == 0) return t;
    if (easeType < 1 || easeType > 12) return t;

    // Official BlockArea easing types: In/Out/InOut powers 2 through 5.
    const int power = (easeType - 1) / 3 + 2;
    const int variant = (easeType - 1) % 3;
    if (variant == 0) return powf(t, (float)power);
    if (variant == 1) return 1.0f - powf(1.0f - t, (float)power);
    return t < 0.5f
               ? 0.5f * powf(2.0f * t, (float)power)
               : 1.0f - 0.5f * powf(2.0f - 2.0f * t, (float)power);
}

static float evaluateOfficialEase(float t, int easeType) {
    const float scaled = std::max(0.0f, std::min(1.0f, t)) * 100.0f;
    const float index = floorf(scaled);
    const float fraction = scaled - index;
    const float a = evaluateOfficialEaseRaw(index * 0.01f, easeType);
    const float b = evaluateOfficialEaseRaw(std::min(index + 1.0f, 100.0f) * 0.01f, easeType);
    return a + (b - a) * fraction;
}

static void evaluateBlockArea(const BlockArea& area, float timeSec,
                              BlockAreaRenderState& state) {
    // ============================================================
    // 1) alpha 四段式时序 + isActive 判定
    //    [appearTime, enableTime)  淡入
    //    [enableTime, disableTime) 全显（Active）
    //    [disableTime, disappearTime) 淡出
    // ============================================================
    if (timeSec < area.appearTime || timeSec >= area.disappearTime) {
        state.alpha = 0.0f;
    } else if (timeSec < area.enableTime) {
        float span = area.enableTime - area.appearTime;
        state.alpha = (span > 1e-3f) ? (timeSec - area.appearTime) / span : 1.0f;
    } else if (timeSec < area.disableTime) {
        state.alpha = 1.0f;
    } else {
        float span = area.disappearTime - area.disableTime;
        state.alpha = (span > 1e-3f) ? 1.0f - (timeSec - area.disableTime) / span : 0.0f;
    }
    if (state.alpha < 0.0f) state.alpha = 0.0f;
    if (state.alpha > 1.0f) state.alpha = 1.0f;

    state.isActive = (timeSec >= area.enableTime && timeSec < area.disableTime);

    // Coordinates are percentages relative to the viewport, centered at 0.5.
    const float worldW = orthoRight - orthoLeft;
    const float worldH = orthoTop   - orthoBottom;
    auto nx2wx = [&](float nx) { return orthoLeft   + nx * worldW; };
    auto ny2wy = [&](float ny) { return orthoBottom + ny * worldH; };
    const float baseX = nx2wx((area.bottomLeftX + area.topRightX) * 0.5f);
    const float baseY = ny2wy((area.bottomLeftY + area.topRightY) * 0.5f);
    float centerX = baseX;
    float centerY = baseY;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float rotation = 0.0f;
    const float tiny = 1.12103877e-44f;
    auto safeDivide = [&](float numerator, float denominator) {
        return fabsf(denominator) < tiny ? 1.0f : numerator / denominator;
    };
    auto segmentProgress = [&](float start, float end) {
        return end <= start
                   ? 1.0f
                   : std::max(0.0f, std::min(1.0f, (timeSec - start) / (end - start)));
    };
    // 官方谱的 BlockArea 用 0-14 官方缓动；RPEN 直接保留 RPE easing id，走通用缓动表
    auto easeAt = [&](float p, int easing) {
        return area.useRpeEasing ? applyEasing(p, easing)
                                 : evaluateOfficialEase(p, easing);
    };

    // Scale keyframes are cumulative: each segment scales around its own
    // anchor, and uses the easing attached to its starting keyframe.
    const auto& scales = area.scaleEvents;
    if (!scales.empty()) {
        scaleX = scales.front().scaleX;
        scaleY = scales.front().scaleY;
        for (size_t i = 0; i + 1 < scales.size(); ++i) {
            const auto& from = scales[i];
            const auto& to = scales[i + 1];
            const bool completed = timeSec >= to.time;
            const float p = segmentProgress(from.time, to.time);
            const float nextScaleX = from.scaleX + (to.scaleX - from.scaleX)
                * (completed ? 1.0f : easeAt(p, from.easingTypeX));
            const float nextScaleY = from.scaleY + (to.scaleY - from.scaleY)
                * (completed ? 1.0f : easeAt(p, from.easingTypeY));
            const float anchorX = nx2wx(from.anchorX);
            const float anchorY = ny2wy(from.anchorY);
            centerX = anchorX + (centerX - anchorX) * safeDivide(nextScaleX, from.scaleX);
            centerY = anchorY + (centerY - anchorY) * safeDivide(nextScaleY, from.scaleY);
            scaleX = nextScaleX;
            scaleY = nextScaleY;
            if (!completed) break;
        }
    }

    // Rotation keyframes likewise accumulate around each starting anchor.
    const auto& rotations = area.rotateEvents;
    if (!rotations.empty()) {
        rotation = rotations.front().rotation;
        for (size_t i = 0; i + 1 < rotations.size(); ++i) {
            const auto& from = rotations[i];
            const auto& to = rotations[i + 1];
            const bool completed = timeSec >= to.time;
            const float p = segmentProgress(from.time, to.time);
            const float nextRotation = from.rotation + (to.rotation - from.rotation)
                * (completed ? 1.0f : easeAt(p, from.easingType));
            const float anchorX = nx2wx(from.anchorX);
            const float anchorY = ny2wy(from.anchorY);
            const float rad = (nextRotation - from.rotation) * 3.14159265359f / 180.0f;
            const float cosA = cosf(rad);
            const float sinA = sinf(rad);
            const float dx = centerX - anchorX;
            const float dy = centerY - anchorY;
            centerX = anchorX + dx * cosA - dy * sinA;
            centerY = anchorY + dx * sinA + dy * cosA;
            rotation = nextRotation;
            if (!completed) break;
        }
    }

    // Movement keyframes describe the block's translated position; convert
    // that position into an offset from its original center.
    const auto& moves = area.moveEvents;
    if (!moves.empty()) {
        float moveX = moves.front().endX;
        float moveY = moves.front().endY;
        for (size_t i = 0; i + 1 < moves.size(); ++i) {
            const auto& from = moves[i];
            const auto& to = moves[i + 1];
            const bool completed = timeSec >= to.time;
            const float p = segmentProgress(from.time, to.time);
            moveX = from.endX + (to.endX - from.endX)
                * (completed ? 1.0f : easeAt(p, from.easingTypeX));
            moveY = from.endY + (to.endY - from.endY)
                * (completed ? 1.0f : easeAt(p, from.easingTypeY));
            if (!completed) break;
        }
        centerX += nx2wx(moveX) - baseX;
        centerY += ny2wy(moveY) - baseY;
    }

    state.centerX = centerX;
    state.centerY = centerY;
    state.scaleX = scaleX;
    state.scaleY = scaleY;
    state.rotation = rotation;
}

// ============================================================
// 谱面加载
// ============================================================

bool loadChartGame(const Chart& chart) {
    chartState.currentChart = chart;
    chartState.chartLoaded = true;
    chartState.chartStartTime = glfwGetTime();
    chartState.chartCurrentTime = 0.0f;

    // 清单覆盖的渲染参数。这里必须无条件赋值：哨兵（-1 / 0）= 清单没写，
    //   回落到引擎默认，否则上一首的 setting 会跟着换曲留下来。
    backgroundDimBase  = chart.meta.backgroundDim >= 0.0f ? chart.meta.backgroundDim : 0.2f;
    playfieldMaxAspect = chart.meta.aspectRatio > 0.0f
                       ? chart.meta.aspectRatio : PLAYFIELD_MAX_ASPECT;
    lineLengthPx       = chart.meta.lineLength > 0.0f
                       ? chart.meta.lineLength * (float)REFERENCE_HEIGHT : LINE_LENGTH_PX;
    backgroundDimAlpha = backgroundDimBase;
    updateOrthoProjection();

    // 把官谱的 maxAllowedBeat 传入运行时状态，
    //   供 hold 积分 / 渲染的越界截停使用。
    chartState.maxAllowedBeat = chart.maxAllowedBeat;
    chartState.officialFormat = chart.officialFormat;

    // 清掉上一局残留的打击特效，避免重开/换曲时闪出旧粒子
    clearHitEffects();

    // extra.json 的特效着色器随谱面走，换曲就丢
    clearExtraEffectPrograms();

    chartState.noteCount = 0;
    chartState.totalNotes = 0;
    chartState.activeLineCount = (int)chart.judgeLines.size();
    lineHasHoldNotes.assign(chartState.activeLineCount, 0);

    chartState.lineStates.resize(chartState.activeLineCount);
    for (int i = 0; i < chartState.activeLineCount; ++i) {
        chartState.lineStates[i].moveX = 0.0f;
        chartState.lineStates[i].moveY = 0.0f;
        chartState.lineStates[i].rotate = 0.0f;
        chartState.lineStates[i].alpha = 1.0f;
        chartState.lineStates[i].colorR = 255.0f;
        chartState.lineStates[i].colorG = 236.0f;
        chartState.lineStates[i].colorB = 159.0f;
        chartState.lineStates[i].speed = 10.0f;
        updateLineVectorsForAngle(0.0f,
            chartState.lineStates[i].lineDirX,
            chartState.lineStates[i].lineDirY,
            chartState.lineStates[i].lineNormalX,
            chartState.lineStates[i].lineNormalY);
        chartState.lineStates[i].waveOffsetX = 0.0f;
        chartState.lineStates[i].waveOffsetY = 0.0f;
    }

    // 初始化 BlockArea 运行时状态（噪域）
    chartState.blockAreaStates.assign(chart.blockAreas.size(), BlockAreaRenderState{});

    // UTF-8 图集只按建图时那串字收集码点，先把谱面里所有文字预热好，
    // 否则后续事件里的汉字会被静默跳过。
    {
        std::string textSample;
        for (size_t li = 0; li < chart.judgeLines.size(); ++li) {
            const std::vector<TextEvent>& texts = chart.judgeLines[li].textEvents;
            for (size_t e = 0; e < texts.size(); ++e) {
                textSample += texts[e].startText;
                textSample += ' ';
                textSample += texts[e].endText;
                textSample += ' ';
            }
        }
        if (!textSample.empty()) primeUTF8TextAtlas(UI_FONT_SIZE_PX * uiScale, textSample.c_str());
    }

    int totalNoteCount = 0;
    int scoringEventCount = 0;
    for (int li = 0; li < chartState.activeLineCount; ++li) {
        const JudgeLine& line = chart.judgeLines[li];
        for (const auto& cn : line.notes) {
            if (!cn.isFake) {
                totalNoteCount++;
                scoringEventCount += 1;
            }
        }
    }
    chartState.totalNotes = totalNoteCount;
    chartState.scoringEvents = scoringEventCount;
    chartState.baseScore = (scoringEventCount > 0) ? (1000000.0f / scoringEventCount) : 0.0f;
    chartState.baseScoreInt = (scoringEventCount > 0) ? (1000000 / scoringEventCount) : 0;
    chartState.scoreRemainder = (scoringEventCount > 0) ? (1000000 % scoringEventCount) : 0;
    chartState.remainderGiven = 0;
    chartState.judgedEvents = 0;
    resetManualJudgmentState();

    initNotes(totalNoteCount + 64);

    // 资源包配置的默认打击特效色（RPE tintHitFx 没给时用它）
    float defaultFxR = 1.0f, defaultFxG = 0.9255f, defaultFxB = 0.6235f;
    resourcePackFxColor(defaultFxR, defaultFxG, defaultFxB);

    int noteIdx = 0;
    for (int li = 0; li < chartState.activeLineCount; ++li) {
        const JudgeLine& line = chart.judgeLines[li];
        for (const auto& cn : line.notes) {
            if (noteIdx >= (int)notes.size()) break;
            if (cn.isFake) continue;

            float noteTimeSec = chart.timeToSeconds(cn.startTime);

            notes[noteIdx].active = false;
            notes[noteIdx].type = cn.toInternalType();
            notes[noteIdx].speed = cn.speed * line.bpmFactor * RPE_SPEED_BASE;
            notes[noteIdx].alpha = cn.alpha / 255.0f;

            // Hold 时长按谱面实际值使用，只保护负值（endTime < startTime 的坏数据）
            float rawHoldDur = 0.0f;
            if (cn.type == 2) {  // RPE 口径 type 2 = Hold
                rawHoldDur = chart.timeToSeconds(cn.endTime) - noteTimeSec;
                if (rawHoldDur < 0.0f) rawHoldDur = 0.0f;
            }
            notes[noteIdx].holdDuration = rawHoldDur;
            if (cn.type == 2) lineHasHoldNotes[li] = 1;
            notes[noteIdx].holdEndBeat = (cn.type == 2)
                ? chart.secondsToTime(noteTimeSec + rawHoldDur).toFloat()
                : 0.0f;
            notes[noteIdx].holdSpeedIntegralToEnd = (cn.type == 2)
                ? line.integralHoldSpeed(
                    0.0f, notes[noteIdx].holdEndBeat, chart.maxAllowedBeat > 0.0f, chart)
                : 0.0f;

            notes[noteIdx].holdTimer = 0.0f;
            notes[noteIdx].holdStarted = false;
            notes[noteIdx].holdReleased = false;
            notes[noteIdx].holdFxTimer = 0.0f;
            notes[noteIdx].holdPulseCount = 0;
            notes[noteIdx].headJudged = false;
            notes[noteIdx].headPerfect = false;
            notes[noteIdx].holdHeadJudge = JUDGE_PERFECT;
            notes[noteIdx].holdFinished = false;
            notes[noteIdx].manualPreJudged = false;
            notes[noteIdx].manualHoldUpTime = 0.0f;
            notes[noteIdx].headOffset = 0.0f;

            notes[noteIdx].chartTime = noteTimeSec;
            notes[noteIdx].chartBeat = chart.secondsToTime(noteTimeSec).toFloat();
            notes[noteIdx].speedIntegralToNote =
                line.integralSpeed(0.0f, notes[noteIdx].chartBeat, chart);
            notes[noteIdx].rpePosX = cn.positionX;
            notes[noteIdx].rpeYOffset = cn.yOffset;
            notes[noteIdx].sizeScale = cn.size;
            notes[noteIdx].judgeArea = cn.judgeArea;
            notes[noteIdx].activationPosX = cn.positionX;
            if (!line.posControl.empty()) {
                notes[noteIdx].activationPosX *=
                    line.getPosControl(notes[noteIdx].activationPosX);
            }
            notes[noteIdx].activationSize = cn.size;
            if (!line.sizeControl.empty()) {
                notes[noteIdx].activationSize *=
                    line.getSizeControl(notes[noteIdx].activationPosX);
            }
            notes[noteIdx].activationYOffset = cn.yOffset;
            if (!line.yControl.empty()) {
                notes[noteIdx].activationYOffset *=
                    line.getYControl(notes[noteIdx].activationPosX);
            }
            notes[noteIdx].renderAlpha = notes[noteIdx].alpha;
            if (!line.alphaControl.empty()) {
                notes[noteIdx].renderAlpha *=
                    line.getAlphaControl(notes[noteIdx].activationPosX);
            }
            notes[noteIdx].renderSkewAngle = line.skewControl.empty()
                ? 0.0f
                : line.getSkewControl(notes[noteIdx].activationPosX);
            // RPE 的 tint / tintHitEffects 都是 0-255，没给就不染色、特效色沿用默认
            notes[noteIdx].tintR = cn.hasTint ? cn.tint[0] / 255.0f : 1.0f;
            notes[noteIdx].tintG = cn.hasTint ? cn.tint[1] / 255.0f : 1.0f;
            notes[noteIdx].tintB = cn.hasTint ? cn.tint[2] / 255.0f : 1.0f;
            notes[noteIdx].fxR = cn.hasTintHitFx ? cn.tintHitFx[0] / 255.0f : defaultFxR;
            notes[noteIdx].fxG = cn.hasTintHitFx ? cn.tintHitFx[1] / 255.0f : defaultFxG;
            notes[noteIdx].fxB = cn.hasTintHitFx ? cn.tintHitFx[2] / 255.0f : defaultFxB;
            notes[noteIdx].visibleTime = cn.visibleTime;
            notes[noteIdx].above = cn.above;
            notes[noteIdx].judgeLineIdx = li;
            notes[noteIdx].dist = 0.0f;

            noteIdx++;
        }
    }

    chartState.noteCount = noteIdx;


    // 多押标记
    {
        std::vector<float> times(noteIdx);
        for (int i = 0; i < noteIdx; i++) times[i] = notes[i].chartTime;
        std::vector<float> sorted = times;
        std::sort(sorted.begin(), sorted.end());
        for (int i = 0; i < noteIdx; i++) {
            float t = times[i];
            auto it = std::lower_bound(sorted.begin(), sorted.end(), t);
            bool hasDup = false;
            if (it != sorted.end() && *it == t) {
                auto next = it; ++next;
                if (next != sorted.end() && *next == t) hasDup = true;
            }
            if (!hasDup && it != sorted.begin()) {
                auto prev = it; --prev;
                if (*prev == t) hasDup = true;
            }
            notes[i].isMulti = hasDup;
        }
    }

    activeNoteIndices.clear();
    activeNoteIndices.reserve(noteIdx);
    pendingNoteActivations.clear();
    mergedActiveNoteIndices.clear();
    lineSpeedIntegralAtCurrentBeat.resize(chartState.activeLineCount);
    hasCachedLineSpeedIntegralBeat = false;

    comboCount = 0;
    maxCombo = 0;
    score = 0;
    resetJudgeCounts();

    pauseState = PAUSE_NONE;

    // 重置过渡效果（新谱面从一开始就是完全不透明 UI + 正常背景压暗）
    uiGlobalAlpha = 1.0f;
    backgroundDimAlpha = backgroundDimBase;

    // 入场动画开始前先应用谱面 chartTime=0 的判定线状态，
    // 这样折叠的是正确的初始位置、旋转、颜色和谱面缩放。
    updateChartGame(0.0f);

    return true;
}

// AP/FC 提示器 只在谱面没写 colorEvents 时决定判定线底色。
//   bad + miss == 0 → 仍在 AP/FC 轨道上：无 good 染黄，有 good 染蓝
//   出过 bad / miss，或提示器关闭 → 白色
static void applyApFcLineColor(const JudgeLine& line, float& r, float& g, float& b) {
    if (!line.colorEvents.empty()) return;   // 谱面自带颜色，提示器不介入

    const bool onTrack = apFcIndicator &&
                         judgeCounts[JUDGE_BAD] + judgeCounts[JUDGE_MISS] == 0;
    if (!onTrack) {
        r = (float)LINE_HINT_OFF_RGB[0];
        g = (float)LINE_HINT_OFF_RGB[1];
        b = (float)LINE_HINT_OFF_RGB[2];
    } else if (judgeCounts[JUDGE_GOOD] == 0) {
        resourcePackColorPerfect(r, g, b);
        r *= 255.0f; g *= 255.0f; b *= 255.0f;
    } else {
        resourcePackColorGood(r, g, b);
        r *= 255.0f; g *= 255.0f; b *= 255.0f;
    }
}

void updateChartGame(float deltaTime) {
    if (!chartState.chartLoaded) return;

    float timef = chartState.currentChart.secondsToTime(chartState.chartCurrentTime).toFloat();
    updateLineSpeedIntegrals(timef);

    for (int i = 0; i < chartState.activeLineCount; ++i) {
        JudgeLine& line = chartState.currentChart.judgeLines[i];
        JudgeLineRenderState& state = chartState.lineStates[i];

        line.updateAllEvents(timef);

        state.moveX = line.getMoveX();
        state.moveY = line.getMoveY();
        state.rotate = line.getRotate();
        state.alpha = line.getAlpha() / 255.0f;
        state.speed = line.getSpeed();
        state.scaleX = line.getScaleX();
        state.scaleY = line.getScaleY();
        state.incline = line.getIncline();

        state.currentText = line.getText();
        state.textAlpha = state.alpha;

        float r, g, b;
        line.getColor(r, g, b);
        applyApFcLineColor(line, r, g, b);
        state.colorR = r;
        state.colorG = g;
        state.colorB = b;

        updateLineVectorsForAngle(state.rotate,
            state.lineDirX, state.lineDirY,
            state.lineNormalX, state.lineNormalY);

        state.waveOffsetX = rpeToWorldX(state.moveX);
        state.waveOffsetY = rpeToWorldY(state.moveY);
    }

    // 更新 BlockArea（噪域）运行时状态
    //   官谱的 blockArea 用的是"秒"作为时间单位，与 chartCurrentTime 一致
    const size_t blockCount = chartState.currentChart.blockAreas.size();
    if (chartState.blockAreaStates.size() != blockCount) {
        chartState.blockAreaStates.assign(blockCount, BlockAreaRenderState{});
    }
    const float blockTimeSec = (float)chartState.chartCurrentTime;
    for (size_t i = 0; i < blockCount; ++i) {
        evaluateBlockArea(chartState.currentChart.blockAreas[i],
                          blockTimeSec,
                          chartState.blockAreaStates[i]);
    }

    // 噪域状态就绪后再刷新输入屏蔽与 BGM 低通滤波（两者共用"被挡触点"）
    updateBlockTouchInput(deltaTime);
    syncBlockAudio(hasActiveBlockedTouch(), deltaTime);
}

void updateNoteActivation() {
    if (!chartState.chartLoaded) return;

    const float timef =
        chartState.currentChart.secondsToTime(chartState.chartCurrentTime).toFloat();
    updateLineSpeedIntegrals(timef);
    const float halfW = noteHalfWidthWorld();
    const float clipPadX = (orthoRight - orthoLeft) * 0.02f;
    const float clipPadY = (orthoTop - orthoBottom) * 0.02f;
    const float clipLeft = orthoLeft - clipPadX;
    const float clipRight = orthoRight + clipPadX;
    const float clipBottom = orthoBottom - clipPadY;
    const float clipTop = orthoTop + clipPadY;

    pendingNoteActivations.clear();
    for (int i = 0; i < chartState.noteCount; ++i) {
        Note& note = notes[i];
        const float timeToHit = note.chartTime - chartState.chartCurrentTime;
        if (Autoplay && !note.headJudged && !note.hitSoundHandled &&
            timeToHit >= 0.0f &&
            timeToHit <= NOTE_JUDGEMENT_LOOKAHEAD_SEC) {
            note.hitSoundHandled = scheduleChartHitSound(
                note.type, (double)note.chartTime);
        }
        if (note.active || note.headJudged) continue;

        const int lineIdx = note.judgeLineIdx;
        if (lineIdx < 0 || lineIdx >= chartState.activeLineCount) continue;

        const JudgeLine& line = chartState.currentChart.judgeLines[lineIdx];
        const JudgeLineRenderState& state = chartState.lineStates[lineIdx];
        float dist = ppsToWorldSpeedY(note.speed) *
            (note.speedIntegralToNote - lineSpeedIntegralAtCurrentBeat[lineIdx]);
        if (!note.above) dist = -dist;

        const float offsetX = rpeToWorldX(note.activationPosX) * state.lineDirX;
        const float offsetY = rpeToWorldX(note.activationPosX) * state.lineDirY;
        const float yOffsetWorld = rpeToWorldY(note.activationYOffset);
        const float radius = halfW * note.activationSize * 1.6f + 0.25f;
        const float headX = state.waveOffsetX + offsetX +
            state.lineNormalX * (dist + yOffsetWorld);
        const float headY = state.waveOffsetY + offsetY +
            state.lineNormalY * (dist + yOffsetWorld);

        bool intersectsViewport =
            headX + radius >= clipLeft && headX - radius <= clipRight &&
            headY + radius >= clipBottom && headY - radius <= clipTop;

        if (note.type == NOTE_TYPE_HOLD && !intersectsViewport) {
            const float tailIntegral =
                note.holdSpeedIntegralToEnd -
                lineHoldSpeedIntegralAtCurrentBeat[lineIdx];
            float tailDist = ppsToWorldSpeedY(note.speed) * tailIntegral;
            if (!note.above) tailDist = -tailDist;
            const float tailX = state.waveOffsetX + offsetX +
                state.lineNormalX * (tailDist + yOffsetWorld);
            const float tailY = state.waveOffsetY + offsetY +
                state.lineNormalY * (tailDist + yOffsetWorld);
            intersectsViewport =
                (std::max(headX, tailX) + radius >= clipLeft) &&
                (std::min(headX, tailX) - radius <= clipRight) &&
                (std::max(headY, tailY) + radius >= clipBottom) &&
                (std::min(headY, tailY) - radius <= clipTop);
        }

        const bool nearJudgement =
            timeToHit <= NOTE_JUDGEMENT_LOOKAHEAD_SEC;
        if (intersectsViewport || nearJudgement) {
            note.active = true;
            note.dist = dist;
            pendingNoteActivations.push_back(i);
        }
    }
    if (!pendingNoteActivations.empty()) {
        mergedActiveNoteIndices.clear();
        const size_t mergedSize =
            activeNoteIndices.size() + pendingNoteActivations.size();
        if (mergedActiveNoteIndices.capacity() < mergedSize) {
            mergedActiveNoteIndices.reserve(mergedSize);
        }

        size_t activePos = 0;
        size_t pendingPos = 0;
        while (activePos < activeNoteIndices.size() &&
               pendingPos < pendingNoteActivations.size()) {
            if (activeNoteIndices[activePos] <= pendingNoteActivations[pendingPos]) {
                mergedActiveNoteIndices.push_back(activeNoteIndices[activePos++]);
            } else {
                mergedActiveNoteIndices.push_back(
                    pendingNoteActivations[pendingPos++]);
            }
        }
        while (activePos < activeNoteIndices.size()) {
            mergedActiveNoteIndices.push_back(activeNoteIndices[activePos++]);
        }
        while (pendingPos < pendingNoteActivations.size()) {
            mergedActiveNoteIndices.push_back(
                pendingNoteActivations[pendingPos++]);
        }
        activeNoteIndices.swap(mergedActiveNoteIndices);
        mergedActiveNoteIndices.clear();
    }
}

void resetNoteActivation() {
    activeNoteIndices.clear();
    pendingNoteActivations.clear();
    mergedActiveNoteIndices.clear();
    for (int i = 0; i < chartState.noteCount; ++i) {
        if (notes[i].active) activeNoteIndices.push_back(i);
    }
}

void resetChartGame() {
    stopHitSoundVoices();
    suspendBlockAudio();          // 换谱 / 退出时立刻摘掉低通，不留下一次的状态
    chartState.chartLoaded = false;
    resetManualJudgmentState();
    chartState.chartCurrentTime = 0.0f;
    chartState.noteCount = 0;
    chartState.activeLineCount = 0;
    chartState.blockAreaStates.clear();   // 清空噪域状态
    initNotes();
    activeNoteIndices.clear();
    lineSpeedIntegralAtCurrentBeat.clear();
    lineHoldSpeedIntegralAtCurrentBeat.clear();
    lineHasHoldNotes.clear();
    hasCachedLineSpeedIntegralBeat = false;
    uiGlobalAlpha = 1.0f;
    backgroundDimAlpha = backgroundDimBase;

    // 复位入场动画状态
    chartIntroActive   = false;
    chartIntroProgress = 1.0f;
    judgeLineAnimationScaleX = 1.0f;

    // 复位
    pauseOverlayAlpha = 0.0f;
    pauseBlurAmount   = 0.0f;
    ma_sound_stop(&pauseSound);
    if (endingSoundInitialized) ma_sound_stop(&endingSound);
}

// ============================================================
// 判定统计
// ============================================================

void resetJudgeCounts() {
    for (int i = 0; i < JUDGE_COUNT; ++i) {
        judgeCounts[i] = 0;
    }
    earlyCount = 0;
    lateCount  = 0;
    comboCount = 0;
    maxCombo = 0;
    score = 0;
    manualJudgeTiming.reset();
}

// Perfect+ 与 Perfect 同权，因此结果与接入 Perfect+ 之前逐位相同。
static int judgedPerfectCount() {
    return judgeCounts[JUDGE_PERFECT] + judgeCounts[JUDGE_PERFECT_PLUS];
}

// 分母是谱面音符总数（不是已判定数），与 judge.rs 的 accuracy() 一致。
float manualAccuracy() {
    const int notes = chartState.totalNotes;
    if (notes <= 0) return 0.0f;
    return (judgedPerfectCount() + judgeCounts[JUDGE_GOOD] * 0.65) / (float)notes;
}

float manualRealTimeAccuracy() {
    int counted = 0;
    for (int i = 0; i < JUDGE_COUNT; ++i) counted += judgeCounts[i];
    if (counted <= 0) return 1.0f;
    return (judgedPerfectCount() + judgeCounts[JUDGE_GOOD] * 0.65) / (float)counted;
}

// score = 准确率 × 90% + 最大连击率 × 10%；全 P 直接满分。
int manualScore(bool noComboScore) {
    const int notes = chartState.totalNotes;
    if (notes <= 0) return 0;
    const double total = 1000000.0;
    if (judgedPerfectCount() == notes) return (int)total;
    const double acc = manualAccuracy();
    if (noComboScore) return (int)std::lround(acc * total);
    const double value = (0.9 * acc + (double)maxCombo / notes * 0.1) * total;
    return (int)std::lround(value);
}

void commitJudge(JudgeType type, float offset, bool recordOffset) {
    if (type < 0 || type >= JUDGE_COUNT) return;

    judgeCounts[type]++;
    chartState.judgedEvents++;

    const bool finite = std::isfinite(offset);
    if (finite) {
        if (offset < 0.0f)      manualJudgeTiming.earlyKind[type]++;
        else if (offset > 0.0f) manualJudgeTiming.lateKind[type]++;
    }
    // Miss 不代表击打精度，不进偏差统计；Drag/Flick/自动判定没有真实计时。
    if (finite && recordOffset && type != JUDGE_MISS) {
        manualJudgeTiming.offsets.push_back(offset);
        const float width = MANUAL_HIST_MAX_MS * 2.0f / MANUAL_HIST_BUCKETS;
        float idx = (offset * 1000.0f + MANUAL_HIST_MAX_MS) / width;
        idx = std::max(0.0f, std::min((float)MANUAL_HIST_BUCKETS - 1.0f, idx));
        manualJudgeTiming.hist[(int)idx]++;
    }
    // judge.rs 的 early/late 只统计 Good 命中。
    if (finite && type == JUDGE_GOOD) manualJudgeTiming.goodDiffs.push_back(offset);

    // 血条：大 P/Perfect 回血，Good 微增，Bad 小扣，Miss 大扣。
    static const float HP_DELTA[JUDGE_COUNT] = {0.01f, 0.002f, -0.06f, -0.12f, 0.02f};
    const float base = HP_DELTA[type];
    const float delta = base * manualJudgeTiming.hpScale *
                        (base < 0.0f ? manualJudgeTiming.hpAmount : 1.0f);
    manualJudgeTiming.hp = std::max(0.0f, std::min(1.0f, manualJudgeTiming.hp + delta));

    // Perfect / Perfect+ / Good 连击，Bad / Miss 断连。
    if (type == JUDGE_PERFECT || type == JUDGE_PERFECT_PLUS || type == JUDGE_GOOD) {
        comboCount++;
        if (comboCount > maxCombo) maxCombo = comboCount;
    } else {
        comboCount = 0;
    }

    // 分数由判定结果推导，而不是逐音符累加，保证与 judge.rs 逐位一致。
    score = manualScore();
}

void addJudge(JudgeType type) {
    commitJudge(type, 0.0f, false);
}

void calculateResult() {
    resultData.perfectCount = judgedPerfectCount();
    resultData.perfectPlusCount = judgeCounts[JUDGE_PERFECT_PLUS];
    resultData.goodCount = judgeCounts[JUDGE_GOOD];
    resultData.badCount = judgeCounts[JUDGE_BAD];
    resultData.missCount = judgeCounts[JUDGE_MISS];
    resultData.numOfNotes = chartState.totalNotes;
    resultData.earlyCount = 0;
    resultData.lateCount  = 0;
    for (float diff : manualJudgeTiming.goodDiffs) {
        if (diff < 0.0f) resultData.earlyCount++;
        else resultData.lateCount++;
    }
    resultData.maxCombo = maxCombo;
    resultData.finalScore = manualScore();
    resultData.accuracy = manualAccuracy();

    // mean = 有效命中的平均偏差；std = 含 Miss 的 RMS（计分协议口径）。
    const size_t n = manualJudgeTiming.offsets.size();
    double mean = 0.0;
    if (n > 0) {
        double sum = 0.0;
        for (float off : manualJudgeTiming.offsets) sum += off;
        mean = sum / n;
    }
    double sumSq = 0.0;
    for (float off : manualJudgeTiming.offsets) sumSq += (double)off * off;
    if (chartState.totalNotes > 0) {
        sumSq += (double)judgeCounts[JUDGE_MISS] *
                 MANUAL_MISS_TIMING_SEC * MANUAL_MISS_TIMING_SEC;
        resultData.std = (float)std::sqrt(sumSq / chartState.totalNotes);
    }
    resultData.mean = (float)mean;

    if (chartState.chartLoaded) {
        resultData.songName = chartState.currentChart.meta.name;
        resultData.levelText = chartState.currentChart.meta.level;
        resultData.composer = chartState.currentChart.meta.composer;
    }
}

bool isChartFinished() {
    if (!chartState.chartLoaded) return false;
    if (chartState.noteCount <= 0) return false;

    float lastNoteTime = 0.0f;
    for (int i = 0; i < chartState.noteCount; ++i) {
        if (notes[i].chartTime > lastNoteTime) {
            lastNoteTime = notes[i].chartTime;
        }
        if (notes[i].type == NOTE_TYPE_HOLD) {
            float holdEndTime = notes[i].chartTime + notes[i].holdDuration;
            if (holdEndTime > lastNoteTime) {
                lastNoteTime = holdEndTime;
            }
        }
    }

    if (chartState.chartCurrentTime > lastNoteTime + 2.0f) {
        return true;
    }
    return false;
}

// ============================================================
// 音频
// ============================================================

float musicVolume = 1.0f;
float sfxVolume   = 1.0f;

// 失焦淡出：engine 主音量倍率（0=静音，1=原音量）。
// 与玩家音量分开，避免覆盖滑动条设置；只在引擎已初始化时才写 engine。
static bool  s_audioDucked   = false;
static bool  s_audioEngineOk = false;
static float s_duckGain      = 1.0f;
static const float AUDIO_DUCK_SEC = 0.30f;

void setAudioDucked(bool ducked) {
    s_audioDucked = ducked;
}

void updateAudioDuck(float deltaTime) {
    if (!s_audioEngineOk) return;
    const float target = s_audioDucked ? 0.0f : 1.0f;
    if (deltaTime > 0.0f) {
        const float step = deltaTime / AUDIO_DUCK_SEC;
        if (s_duckGain < target)      s_duckGain = std::min(target, s_duckGain + step);
        else if (s_duckGain > target) s_duckGain = std::max(target, s_duckGain - step);
    } else {
        s_duckGain = target;
    }
    ma_engine_set_volume(&audioEngine, s_duckGain);
}

// 加载失败时 sound 是全零结构，set_volume 只写结构体内的字段，安全
void applyMusicVolume() {
    if (bgmSoundInitialized) {
        ma_sound_set_volume(&bgmSound, musicVolume);
    }
    if (endingSoundInitialized) {
        ma_sound_set_volume(&endingSound, musicVolume);
    }
}

static std::string pickSfxPath(const char* packBase, const char* builtin) {
    static const char* kExtensions[] = {".ogg", ".wav", ".mp3"};
    for (const char* ext : kExtensions) {
        const std::string name = std::string(packBase) + ext;
        const std::string path = resourcePackFile(name.c_str());
        if (!path.empty()) return path;
    }
    return builtin;
}

// 先试资源包同名音效，解码失败再退回内置；都失败时留下全零结构
static bool initSfxSound(ma_sound* sound, const char* packBase,
                         const char* builtin) {
    const std::string path = pickSfxPath(packBase, builtin);
    ma_result result = ma_sound_init_from_file(&audioEngine, path.c_str(),
                                               MA_SOUND_FLAG_DECODE,
                                               NULL, NULL, sound);
    if (result == MA_SUCCESS) return true;
    if (path != builtin) {
        std::cerr << "Failed to load " << path << ", using " << builtin << std::endl;
        result = ma_sound_init_from_file(&audioEngine, builtin,
                                         MA_SOUND_FLAG_DECODE,
                                         NULL, NULL, sound);
        if (result == MA_SUCCESS) return true;
    }
    std::cerr << "Failed to load " << path << std::endl;
    *sound = ma_sound{};
    return false;
}

static void reloadEndingSound() {
    if (endingSoundInitialized) {
        ma_sound_uninit(&endingSound);
        endingSound = ma_sound{};
        endingSoundInitialized = false;
    }

    // 打包资源里是小写 assets/ending.ogg（另有一份 10MB 的 .wav）。
    // 旧代码写 "assets/Ending.wav"（大写 E）：Windows 大小写不敏感能加载，
    // Android / Linux 区分大小写就直接失败 → 结算界面没有背景音乐。
    static const char* kBuiltin[] = {
        "assets/ending.ogg", "assets/ending.wav", "assets/Ending.wav"
    };
    const std::string packed = pickSfxPath("ending", kBuiltin[0]);
    const char* paths[4] = {
        packed.c_str(), kBuiltin[0], kBuiltin[1], kBuiltin[2]
    };

    // 不用 STREAM|ASYNC：移动端异步流在 start/seek 时可能还没就绪。
    // 结算音乐只有几十秒，一次性解码进内存最稳，seek 也一定有效。
    ma_result result = MA_INVALID_ARGS;
    for (const char* path : paths) {
        if (path == NULL || path[0] == '\0') continue;
        result = ma_sound_init_from_file(&audioEngine, path,
                                         MA_SOUND_FLAG_DECODE,
                                         NULL, NULL, &endingSound);
        if (result == MA_SUCCESS) {
            std::cerr << "[Audio] ending music loaded: " << path << std::endl;
            break;
        }
    }

    if (result == MA_SUCCESS) {
        ma_sound_set_looping(&endingSound, MA_TRUE);
        endingSoundInitialized = true;
    } else {
        std::cerr << "[Audio] failed to load ending music (tried "
                  << "assets/ending.ogg / ending.wav, code=" << (int)result
                  << ")" << std::endl;
        endingSound = ma_sound{};
        endingSoundInitialized = false;
    }
}

static void destroyHitSoundVoices() {
    for (int type = 0; type < 3; ++type) {
        for (int i = 1; i < HIT_SOUND_VOICE_COUNT; ++i) {
            if (hitSoundVoices[type][i] != NULL) {
                ma_sound_uninit(hitSoundVoices[type][i]);
                hitSoundVoices[type][i] = NULL;
            }
        }
    }
}

// voice 0 直接复用模板本身，其余用 ma_sound_init_copy 复制
static bool createHitSoundVoices(ma_sound* const templates[3]) {
    for (int type = 0; type < 3; ++type) {
        hitSoundVoices[type][0] = templates[type];
        for (int i = 1; i < HIT_SOUND_VOICE_COUNT; ++i) {
            ma_result result = ma_sound_init_copy(&audioEngine, templates[type],
                MA_SOUND_FLAG_DECODE, NULL, &extraHitSoundVoices[type][i - 1]);
            if (result != MA_SUCCESS) {
                std::cerr << "Failed to initialize hit-sound voice, code="
                          << (int)result << std::endl;
                destroyHitSoundVoices();
                for (int t = 0; t < 3; ++t) hitSoundVoices[t][0] = NULL;
                return false;
            }
            hitSoundVoices[type][i] = &extraHitSoundVoices[type][i - 1];
        }
    }
    return true;
}

bool initAudio() {
    ma_result result = ma_engine_init(NULL, &audioEngine);
    if (result != MA_SUCCESS) {
        std::cerr << "Failed to initialize audio engine" << std::endl;
        return false;
    }

    if (!initSfxSound(&tapSound, "click", "assets/tap.wav") ||
        !initSfxSound(&dragSound, "drag", "assets/drag.wav") ||
        !initSfxSound(&flickSound, "flick", "assets/flick.wav")) {
        ma_sound_uninit(&flickSound);
        ma_sound_uninit(&dragSound);
        ma_sound_uninit(&tapSound);
        ma_engine_uninit(&audioEngine);
        return false;
    }

    result = ma_sound_init_from_file(&audioEngine, "assets/paused.wav",
                                     MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_ASYNC,
                                     NULL, NULL, &pauseSound);
    if (result != MA_SUCCESS) {
        std::cerr << "Failed to load paused.wav (continuing)" << std::endl;
        pauseSound = ma_sound{};
    }

    reloadEndingSound();

    ma_sound* templates[3] = {&tapSound, &dragSound, &flickSound};
    if (!createHitSoundVoices(templates)) {
        if (endingSoundInitialized) {
            ma_sound_uninit(&endingSound);
            endingSoundInitialized = false;
        }
        ma_sound_uninit(&pauseSound);
        ma_sound_uninit(&flickSound);
        ma_sound_uninit(&dragSound);
        ma_sound_uninit(&tapSound);
        ma_engine_uninit(&audioEngine);
        return false;
    }

    s_audioEngineOk = true;
    s_duckGain = s_audioDucked ? 0.0f : 1.0f;
    ma_engine_set_volume(&audioEngine, s_duckGain);
    applyMusicVolume();

    return true;
}

void reloadResourcePackSounds() {
    stopHitSoundVoices();
    destroyHitSoundVoices();
    // endingSound 由 reloadEndingSound() 自己卸载并重建（含旧版大写名的兜底）
    ma_sound_uninit(&flickSound);
    ma_sound_uninit(&dragSound);
    ma_sound_uninit(&tapSound);

    if (!initSfxSound(&tapSound, "click", "assets/tap.wav") ||
        !initSfxSound(&dragSound, "drag", "assets/drag.wav") ||
        !initSfxSound(&flickSound, "flick", "assets/flick.wav")) {
        std::cerr << "Failed to reload hit sounds" << std::endl;
        return;
    }
    reloadEndingSound();

    ma_sound* templates[3] = {&tapSound, &dragSound, &flickSound};
    createHitSoundVoices(templates);

    applyMusicVolume();
}

bool isAudioFinished() {
    if (!chartState.chartLoaded) return false;
    if (!chartState.hasBgmAudio) return isChartFinished();
    if (!bgmSoundInitialized) return false;
    if (!ma_sound_at_end(&bgmSound)) return false;

    // at_end 是音乐口径：offset > 0 时它比谱面时钟早 offset 秒到终点，
    // 尾部还有音符的话会被切掉。这里只在正 offset 且有 duration 元数据时收口。
    const float offset = chartState.currentChart.meta.offset;
    const float duration = chartState.currentChart.meta.duration;
    if (offset > 0.0f && duration > 0.0f &&
        chartState.chartCurrentTime < (double)(duration - offset)) {
        return false;
    }
    return true;
}

void cleanupAudio() {
    s_audioEngineOk = false;
    s_duckGain = 1.0f;
    if (droppedHitSoundCount > 0) {
        std::cerr << "Dropped hit sounds because no hit-sound voice was available: "
                  << droppedHitSoundCount << std::endl;
    }
    for (int type = 0; type < 3; ++type) {
        for (int i = 1; i < HIT_SOUND_VOICE_COUNT; ++i) {
            if (hitSoundVoices[type][i] != NULL) {
                ma_sound_uninit(hitSoundVoices[type][i]);
                hitSoundVoices[type][i] = NULL;
            }
        }
    }
    if (endingSoundInitialized) {
        ma_sound_uninit(&endingSound);
        endingSound = ma_sound{};
        endingSoundInitialized = false;
    }
    ma_sound_uninit(&pauseSound);
    ma_sound_uninit(&flickSound);
    ma_sound_uninit(&dragSound);
    ma_sound_uninit(&tapSound);
    if (bgmSoundInitialized) {
        shutdownBlockAudio();     // 先把滤波器从节点图摘下，再卸载声音
        ma_sound_uninit(&bgmSound);
        bgmSoundInitialized = false;
    } else {
        shutdownBlockAudio();
    }
    ma_engine_uninit(&audioEngine);
}

void playHitSound(int noteType) {
    playHitSoundAtFrame(noteType,
        ma_engine_get_time_in_pcm_frames(&audioEngine));
}

// ============================================================
// 噪域触碰 → BGM 低通滤波（官方 JudgeControl / ProgressControl）
//   Unity 的 AudioLowPassFilter 挂在谱面 AudioSource 上，不是打击音混音器。
//   LevelControl 序列化预设 1500Hz / 0.1s；Q=1/sqrt(2) 取最大平坦二阶
//   响应，截止点不做谐振抬升。滤波器只串在 bgmSound 后面，其余声音不受影响。
// ============================================================

static const float BLOCK_LPF_CUTOFF    = 1500.0f;
static const float BLOCK_LPF_OPEN      = 22000.0f;   // 释放后的"滤波关闭"
static const float BLOCK_LPF_Q         = 0.7071067811865476f;
static const float BLOCK_LPF_RAMP_SEC  = 0.1f;

static ma_biquad_node s_blockLpf;
static bool   s_blockLpfReady    = false;
static bool   s_blockLpfAttached = false;
static ma_uint32 s_blockLpfChannels = 2;
static bool   s_blockAudioEnabled = false;   // 当前是否启用滤波
static bool   s_blockAudioUsed    = false;   // 是否曾进入过（决定首次瞬时切换）
static float  s_blockAudioCutoff  = BLOCK_LPF_OPEN;
static bool   s_blockAudioRamping = false;
static float  s_blockAudioRampFrom = BLOCK_LPF_OPEN;
static float  s_blockAudioRampTo   = BLOCK_LPF_OPEN;
static float  s_blockAudioRampElapsed = 0.0f;
static float  s_blockAudioRampDuration = BLOCK_LPF_RAMP_SEC;

static void blockLpfCoefficients(double sampleRate, double cutoff,
                                 float& b0, float& b1, float& b2,
                                 float& a0, float& a1, float& a2) {
    // 全通 = 官方的 "filter disabled"
    if (cutoff >= BLOCK_LPF_OPEN - 1.0f) {
        b0 = 1.0f; b1 = 0.0f; b2 = 0.0f;
        a0 = 1.0f; a1 = 0.0f; a2 = 0.0f;
        return;
    }
    const double maxCutoff = sampleRate * 0.45;   // 远离 Nyquist，避免数值奇异
    const double f = std::min(std::max(cutoff, 10.0), maxCutoff);
    const double w = 2.0 * 3.14159265358979323846 * f / sampleRate;
    const double c = cos(w);
    const double alpha = sin(w) / (2.0 * (double)BLOCK_LPF_Q);
    b0 = (float)((1.0 - c) * 0.5);
    b1 = (float)(1.0 - c);
    b2 = (float)((1.0 - c) * 0.5);
    a0 = (float)(1.0 + alpha);
    a1 = (float)(-2.0 * c);
    a2 = (float)(1.0 - alpha);
}

static void applyBlockLpf(float cutoff) {
    if (!s_blockLpfReady) return;
    const ma_uint32 sampleRate = ma_engine_get_sample_rate(&audioEngine);
    if (sampleRate == 0) return;
    float b0, b1, b2, a0, a1, a2;
    blockLpfCoefficients((double)sampleRate, (double)cutoff, b0, b1, b2, a0, a1, a2);
    // reinit 只替换系数、不清空滤波器状态，所以逐帧扫频是平滑无爆音的
    ma_biquad_config cfg = ma_biquad_config_init(
        ma_format_f32, s_blockLpfChannels, b0, b1, b2, a0, a1, a2);
    ma_biquad_node_reinit(&cfg, &s_blockLpf);
}

static void detachBlockLpf() {
    if (!s_blockLpfReady) return;
    if (s_blockLpfAttached) {
        ma_node_graph* graph = ma_engine_get_node_graph(&audioEngine);
        ma_node* soundNode = (ma_node*)&bgmSound;   // engineNode.baseNode 是首成员
        // 声音卸载前把直连端点接回去，滤波器则整个摘出节点图。
        // 必须断开这条输入连接：ma_node_uninit 只 detach 自己的输出总线。
        ma_node_detach_output_bus(soundNode, 0);
        ma_node_attach_output_bus(soundNode, 0, ma_node_graph_get_endpoint(graph), 0);
    }
    // ma_biquad_node_uninit → ma_node_uninit 内部会 detach 所有输出总线
    ma_biquad_node_uninit(&s_blockLpf, NULL);
    s_blockLpfReady = false;
    s_blockLpfAttached = false;
}

static bool ensureBlockLpf() {
    if (s_blockLpfReady) return true;
    if (!bgmSoundInitialized) return false;
    ma_node_graph* graph = ma_engine_get_node_graph(&audioEngine);
    if (graph == NULL) return false;

    ma_uint32 channels = ma_node_get_output_channels((ma_node*)&bgmSound, 0);
    if (channels == 0) channels = 2;
    s_blockLpfChannels = channels;

    // 初始为恒等系数（全通），启用时再 reinit 成 1500Hz 低通
    ma_biquad_node_config cfg =
        ma_biquad_node_config_init(channels, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    if (ma_biquad_node_init(graph, &cfg, NULL, &s_blockLpf) != MA_SUCCESS) return false;
    s_blockLpfReady = true;

    ma_node* soundNode = (ma_node*)&bgmSound;
    ma_node* endpoint = ma_node_graph_get_endpoint(graph);
    if (ma_node_attach_output_bus(soundNode, 0, (ma_node*)&s_blockLpf, 0) != MA_SUCCESS ||
        ma_node_attach_output_bus((ma_node*)&s_blockLpf, 0, endpoint, 0) != MA_SUCCESS) {
        detachBlockLpf();
        return false;
    }
    s_blockLpfAttached = true;
    applyBlockLpf(s_blockAudioCutoff);
    return true;
}

void suspendBlockAudio() {
    // 官方 suspend：若用过就整体 reset，随后以 0 秒立即回到全通，
    // 下一次进入重新算作"首次进入"（瞬时切换）。
    if (s_blockAudioUsed) {
        s_blockAudioEnabled = false;
        s_blockAudioUsed = false;
        s_blockAudioRamping = false;
        s_blockAudioCutoff = BLOCK_LPF_OPEN;
        applyBlockLpf(BLOCK_LPF_OPEN);
    } else {
        s_blockAudioEnabled = false;
        s_blockAudioRamping = false;
    }
}

void onBgmSoundReplaced() {
    detachBlockLpf();
    suspendBlockAudio();
}

void shutdownBlockAudio() {
    onBgmSoundReplaced();
}

void syncBlockAudio(bool touching, float deltaTime) {
    if (!chartState.chartLoaded || pauseState != PAUSE_NONE) {
        suspendBlockAudio();
        return;
    }
    ensureBlockLpf();

    if (s_blockAudioEnabled != touching) {
        const float seconds = s_blockAudioUsed ? BLOCK_LPF_RAMP_SEC : 0.0f;
        s_blockAudioRampFrom = s_blockAudioCutoff;
        s_blockAudioRampTo = touching ? BLOCK_LPF_CUTOFF : BLOCK_LPF_OPEN;
        if (seconds <= 0.0f) {
            s_blockAudioCutoff = s_blockAudioRampTo;
            applyBlockLpf(s_blockAudioCutoff);
            s_blockAudioRamping = false;
        } else {
            s_blockAudioRampElapsed = 0.0f;
            s_blockAudioRampDuration = seconds;
            s_blockAudioRamping = true;
        }
        s_blockAudioEnabled = touching;
        s_blockAudioUsed = s_blockAudioUsed || touching;
    }

    if (s_blockAudioRamping && deltaTime > 0.0f) {
        s_blockAudioRampElapsed += deltaTime;
        float t = s_blockAudioRampElapsed / s_blockAudioRampDuration;
        if (t >= 1.0f) { t = 1.0f; s_blockAudioRamping = false; }
        s_blockAudioCutoff = s_blockAudioRampFrom +
            (s_blockAudioRampTo - s_blockAudioRampFrom) * t;
        applyBlockLpf(s_blockAudioCutoff);
    }
}

void startChartAudio(double chartTime) {
    // 谱面时钟 -> 音乐时钟：musicPos = chartTime + offset
    const double musicPos = chartTime + (double)chartState.currentChart.meta.offset;
    if (!std::isfinite(chartTime) || !std::isfinite(musicPos)) {
        std::cerr << "Cannot start chart audio at an invalid chart time" << std::endl;
        return;
    }

    stopHitSoundVoices();
    chartAudioAnchorFrame = ma_engine_get_time_in_pcm_frames(&audioEngine);
    chartAudioAnchorTime = chartTime;
    chartAudioTimelineValid = true;

    if (!chartState.hasBgmAudio || !bgmSoundInitialized) return;

    // 谱面加载时 bgmSound 被重新初始化，音量回到默认 1.0
    applyMusicVolume();

    ma_uint32 bgmSampleRate = 0;
    if (ma_sound_get_data_format(&bgmSound, NULL, NULL, &bgmSampleRate,
                                 NULL, 0) != MA_SUCCESS ||
        bgmSampleRate == 0) {
        std::cerr << "Failed to get chart audio sample rate" << std::endl;
        return;
    }

    if (bgmSoundInitialized) ma_sound_stop(&bgmSound);
    if (musicPos >= 0.0) {
        const ma_uint64 bgmFrame =
            (ma_uint64)(musicPos * bgmSampleRate + 0.5);
        ma_sound_seek_to_pcm_frame(&bgmSound, bgmFrame);
        ma_sound_set_start_time_in_pcm_frames(&bgmSound, chartAudioAnchorFrame);
    } else {
        // 音乐还没到起点：延迟起播而不是 seek（本项目实测 OGG 中段 seek 会有
        // 0.3~0.8s 空窗），从头起播即可。
        ma_sound_seek_to_pcm_frame(&bgmSound, 0);
        const ma_uint64 delayFrames =
            (ma_uint64)(-musicPos * bgmSampleRate + 0.5);
        ma_sound_set_start_time_in_pcm_frames(&bgmSound, chartAudioAnchorFrame + delayFrames);
    }
    if (ma_sound_start(&bgmSound) != MA_SUCCESS) {
        std::cerr << "Failed to start chart audio" << std::endl;
    }
    // 每次起播都从全频段开始，避免上一首结束时手指仍按在噪域里留下闷音
    suspendBlockAudio();
    // 每首谱面开始时把低通节点挂回 BGM 输出（换谱重建过 ma_sound）
    ensureBlockLpf();
}

// ============================================================
// Note 系统
// ============================================================

void initNotes(int reserveCount) {
    notes.clear();
    notes.reserve(reserveCount);
    for (int i = 0; i < reserveCount; ++i) {
        Note n = {};
        n.active = false;
        n.alpha = NOTE_ALPHA;
        n.holdStarted = false;
        n.holdReleased = false;
        n.holdFxTimer = 0.0f;
        n.holdPulseCount = 0;
        n.headJudged = false;
        n.headPerfect = false;
        n.holdHeadJudge = JUDGE_PERFECT;
        n.manualPreJudged = false;
        n.chartTime = 0.0f;
        n.rpePosX = 0.0f;
        n.rpeYOffset = 0.0f;
        n.sizeScale = 1.0f;
        n.judgeArea = 1.0f;
        n.renderAlpha = NOTE_ALPHA;
        n.renderSkewAngle = 0.0f;
        n.above = true;
        n.judgeLineIdx = 0;
        n.dist = 0.0f;
        n.holdFinished = false;
        notes.push_back(n);
    }
}

int findInactiveNote() {
    for (int i = 0; i < (int)notes.size(); ++i) {
        if (!notes[i].active) return i;
    }
    int oldSize = (int)notes.size();
    int newSize = oldSize == 0 ? 256 : oldSize * 2;
    notes.reserve(newSize);
    for (int i = oldSize; i < newSize; ++i) {
        Note n = {};
        n.active = false;
        n.alpha = NOTE_ALPHA;
        n.holdStarted = false;
        n.holdReleased = false;
        n.holdFxTimer = 0.0f;
        n.holdPulseCount = 0;
        n.headJudged = false;
        n.headPerfect = false;
        n.holdHeadJudge = JUDGE_PERFECT;
        n.manualPreJudged = false;
        n.chartTime = 0.0f;
        n.rpePosX = 0.0f;
        n.rpeYOffset = 0.0f;
        n.sizeScale = 1.0f;
        n.judgeArea = 1.0f;
        n.renderAlpha = NOTE_ALPHA;
        n.renderSkewAngle = 0.0f;
        n.above = true;
        n.judgeLineIdx = 0;
        n.dist = 0.0f;
        n.holdFinished = false;
        notes.push_back(n);
    }
    return oldSize;
}

void spawnNote() {
    int idx = findInactiveNote();
    if (idx < 0 || idx >= (int)notes.size()) return;
    int type = randomNoteType();
    float spawnDist = orthoTop - orthoBottom;
    notes[idx].dist = spawnDist;
    notes[idx].active = true;
    notes[idx].type = type;
    notes[idx].speed = NOTE_SPEED_PPS;
    notes[idx].alpha = NOTE_ALPHA;
    notes[idx].holdStarted = false;
    notes[idx].holdReleased = false;
    notes[idx].holdFxTimer = 0.0f;
    notes[idx].holdPulseCount = 0;
    notes[idx].headJudged = false;
    notes[idx].headPerfect = false;
    notes[idx].holdHeadJudge = JUDGE_PERFECT;
    notes[idx].manualPreJudged = false;
    notes[idx].chartTime = 0.0f;
    notes[idx].rpePosX = 0.0f;
    notes[idx].rpeYOffset = 0.0f;
    notes[idx].sizeScale = 1.0f;
    notes[idx].judgeArea = 1.0f;
    notes[idx].activationPosX = 0.0f;
    notes[idx].activationSize = 1.0f;
    notes[idx].activationYOffset = 0.0f;
    notes[idx].renderAlpha = NOTE_ALPHA;
    notes[idx].renderSkewAngle = 0.0f;
    notes[idx].above = true;
    notes[idx].judgeLineIdx = 0;
    notes[idx].holdFinished = false;
    resourcePackFxColor(notes[idx].fxR, notes[idx].fxG, notes[idx].fxB);
    if (type == NOTE_TYPE_HOLD) {
        notes[idx].holdDuration = 1.0f;
        notes[idx].holdTimer = 0.0f;
    } else {
        notes[idx].holdDuration = 0.0f;
        notes[idx].holdTimer = 0.0f;
    }
}

void createHitEffect(float x, float y, float r, float g, float b, float hitTime,
                     float rotationRad) {
    if (!HIT_EFFECTS_ENABLED) return;

    if (hitEffects.empty()) return;
    if (freeHitEffectIndices.empty()) return;

    const int slot = freeHitEffectIndices.back();
    freeHitEffectIndices.pop_back();
    activeHitEffectIndices.push_back(slot);

    HitEffect& he = hitEffects[slot];
    he.active = true;

    // 用音符真正的命中时刻做锚点，而不是"发现命中的那一帧"
    he.startTime = (hitTime >= 0.0f) ? hitTime
                                     : (float)chartState.chartCurrentTime;

    if (!g_resourcePack.hitFxTinted) {
        r = g = b = 1.0f;   // 不随判定线着色时直接用白色
    }

    he.frame = 0;
    he.x = x;
    he.y = y;
    he.rotation = rotationRad;
    he.colorR = r;
    he.colorG = g;
    he.colorB = b;
    he.particlesActive = !g_resourcePack.hideParticles;
    he.particleElapsed = 0.0f;

    if (g_resourcePack.hideParticles) return;

    // 参考分辨率下 1 参考像素 = WORLD_WIDTH/REFERENCE_WIDTH 世界单位（= 0.005），
    // 再乘演奏区真实世界宽基准，与 Note / 打击特效 sprite 完全同一套比例。
    const float worldScale = ((float)WORLD_WIDTH / (float)REFERENCE_WIDTH) * hitFxWorldScale();
    const float innerRadius = PARTICLES_INNER_RADIUS * worldScale;
    const float particleLife = g_resourcePack.hitFxDuration;

    for (int k = 0; k < PARTICLES_PER_HIT; ++k) {
        Particle& p = he.particles[k];

        const float angle = randomFloat(0.0f, 6.283185307f);
        const float dirX = cosf(angle);
        const float dirY = sinf(angle);
        const float speed = randomFloat(PARTICLE_SPEED_MIN_PPS, PARTICLE_SPEED_MAX_PPS);

        // 保持与原来相近的最大扩散半径（原来线性衰减总位移 ≈ worldSpeed * life / 2）
        const float travel = speed * worldScale * particleLife * 0.5f;

        p.startX = x + dirX * innerRadius;
        p.startY = y + dirY * innerRadius;
        p.deltaX = dirX * travel;
        p.deltaY = dirY * travel;

        // baseSize 是世界单位；点精灵的像素尺寸在 renderHitEffects 里
        // 用 windowHeight/(orthoTop-orthoBottom) 换回去，不再额外乘高度比例。
        p.baseSize = randomFloat(PARTICLE_MIN_SIZE_PX, PARTICLE_MAX_SIZE_PX) *
                     g_resourcePack.hitFxScale * worldScale;
    }
}

// ============================================================
// Note 更新（仅保留 Autoplay 逻辑）
// ============================================================

static void updateNotePositionImpl(Note& n, float currentBeat) {
    if (n.type == NOTE_TYPE_HOLD) {
        if (!n.holdStarted) {
            const float integral =
                n.speedIntegralToNote -
                lineSpeedIntegralAtCurrentBeat[n.judgeLineIdx];
            n.dist = ppsToWorldSpeedY(n.speed) * integral;
            if (!n.above) n.dist = -n.dist;
        } else {
            const float holdEndBeat = n.holdEndBeat;
            float integral;
            if (currentBeat >= holdEndBeat) {
                integral = 0.0f;
            } else {
                integral = n.holdSpeedIntegralToEnd -
                    lineHoldSpeedIntegralAtCurrentBeat[n.judgeLineIdx];
            }
            n.dist = ppsToWorldSpeedY(n.speed) * integral;
            if (!n.above) n.dist = -n.dist;
        }
    } else {
        const float integral =
            n.speedIntegralToNote -
            lineSpeedIntegralAtCurrentBeat[n.judgeLineIdx];
        n.dist = ppsToWorldSpeedY(n.speed) * integral;
        if (!n.above) n.dist = -n.dist;
    }
}

// hold 脉冲打击特效：尾部提前判定后仍继续，直到 hold 真正结束
void updateHoldHitFx(Note& n, float deltaTime, float beatToSec) {
    const float holdEndTime = n.chartTime + n.holdDuration;
    if (chartState.chartCurrentTime >= holdEndTime) return;

    float holdFxIntervalSec = beatToSec / 2.0f;
    if (holdFxIntervalSec < 0.001f) holdFxIntervalSec = 0.001f;

    n.holdFxTimer += deltaTime;
    if (n.holdFxTimer >= holdFxIntervalSec) {
        n.holdFxTimer -= holdFxIntervalSec;
        n.holdPulseCount++;
        // 用计数推算精确脉冲时刻，与帧率解耦
        float pulseTime = n.chartTime + n.holdPulseCount * holdFxIntervalSec;
        float hitX, hitY, rotDeg;
        getNoteHitPosition(n, pulseTime, hitX, hitY, &rotDeg);
        createHitEffect(hitX, hitY, n.fxR, n.fxG, n.fxB, pulseTime,
                        rotDeg * (float)(M_PI / 180.0));
    }
}

void updateNotes(float deltaTime) {
    if (chartState.chartLoaded && !Autoplay) {
        updateManualJudgments(deltaTime);
        size_t write = 0;
        for (int index : activeNoteIndices) {
            if (notes[index].active) activeNoteIndices[write++] = index;
        }
        activeNoteIndices.resize(write);
        return;
    }

    RPETime curTime = chartState.currentChart.secondsToTime(chartState.chartCurrentTime);
    float currentBeat = curTime.toFloat();
    float beatToSec = 60.0f / chartState.currentChart.getBPM(curTime);
    const float halfH = noteHalfHeightWorld();

    const int updateCount = chartState.chartLoaded
        ? (int)activeNoteIndices.size()
        : (int)notes.size();
    for (int pos = 0; pos < updateCount; ++pos) {
        const int i = chartState.chartLoaded ? activeNoteIndices[pos] : pos;
        Note& n = notes[i];
        if (!n.active) continue;

        int lineIdx = n.judgeLineIdx;
        if (lineIdx < 0 || lineIdx >= chartState.activeLineCount) continue;

        const JudgeLineRenderState& ls = chartState.lineStates[lineIdx];
        float lineCenterX = ls.waveOffsetX;
        float lineCenterY = ls.waveOffsetY;

        // Hold 生命周期完成后保持可见，直到音符尾部经过
        if (n.holdFinished) {
            if (chartState.chartLoaded && n.type == NOTE_TYPE_HOLD) {
                updateHoldHitFx(n, deltaTime, beatToSec);
            }
            continue;
        }

        if (chartState.chartLoaded) {
            float timeRemaining = n.chartTime - chartState.chartCurrentTime;
            if (n.type != NOTE_TYPE_HOLD && timeRemaining > 0.0f) continue;

            if (n.type == NOTE_TYPE_HOLD) {
                if (!n.holdStarted) {
                    if (timeRemaining <= 0.0f) {
                        n.holdStarted = true;
                        if (!n.headJudged) {
                            n.headJudged = true;
                            // 自动播放按 judge.rs 的 auto_play_update 走 Perfect+。
                            commitJudge(JUDGE_PERFECT_PLUS, 0.0f, false);
                        }
                        n.headPerfect = true;
                        n.holdHeadJudge = JUDGE_PERFECT_PLUS;
                        n.dist        = 0.0f;
                        n.holdTimer   = 0.0f;
                        n.holdFxTimer = 0.0f;
                        n.holdPulseCount = 0;
                        if (!n.hitSoundHandled) playHitSound(NOTE_TYPE_HOLD);
                        float hitX, hitY, rotDeg;
                        getNoteHitPosition(n, n.chartTime, hitX, hitY, &rotDeg);
                        // 锚定在音符命中时刻
                        createHitEffect(hitX, hitY, n.fxR, n.fxG, n.fxB, n.chartTime,
                                        rotDeg * (float)(M_PI / 180.0));
                    }
                } else {
                    n.holdTimer += deltaTime;
                    updateHoldHitFx(n, deltaTime, beatToSec);

                    float holdEndTime = n.chartTime + n.holdDuration;
                    if (chartState.chartCurrentTime >= holdEndTime - HOLD_TAIL_GRACE && !n.holdFinished) {
                        n.holdReleased = true;
                        n.holdFinished = true;
                    }
                }

            }
            else {
                // Tap / Flick / Drag
                if (timeRemaining <= 0.0f && !n.headJudged) {
                    n.headJudged = true;
                    n.active     = false;
                    commitJudge(JUDGE_PERFECT_PLUS, 0.0f, false);
                    if (!n.hitSoundHandled) playHitSound(n.type);
                    float hitX, hitY, rotDeg;
                    getNoteHitPosition(n, n.chartTime, hitX, hitY, &rotDeg);
                    // 锚定在音符命中时刻
                    createHitEffect(hitX, hitY, n.fxR, n.fxG, n.fxB, n.chartTime,
                                    rotDeg * (float)(M_PI / 180.0));
                }
            }
        }
        else {
            // 无谱面 fallback（不变，hitTime 用默认 -1 即 chartCurrentTime）
            float fallbackSpeedPPS = NOTE_SPEED_PPS;
            float fallbackFallSpeed = ppsToWorldSpeedY(fallbackSpeedPPS);

            if (n.type == NOTE_TYPE_HOLD) {
                float holdLengthWorld = fallbackFallSpeed * n.holdDuration;
                float tailDist = n.dist + holdLengthWorld;
                if (!n.holdStarted) {
                    n.dist -= fallbackFallSpeed * deltaTime;
                    tailDist = n.dist + holdLengthWorld;
                    if (n.dist - halfH <= 0.0f && !n.headJudged) {
                        n.holdStarted = true;
                        n.headJudged  = true;
                        n.headPerfect = true;
                        n.dist        = 0.0f;
                        n.holdTimer   = 0.0f;
                        n.holdFxTimer = 0.0f;
                        n.holdPulseCount = 0;
                        playHitSound(NOTE_TYPE_HOLD);
                        createHitEffect(lineCenterX, lineCenterY,
                                        1.0f, 0.9255f, 0.6235f, -1.0f,
                                        ls.rotate * (float)(M_PI / 180.0));
                    }
                } else {
                    n.holdTimer += deltaTime;
                    tailDist = holdLengthWorld - fallbackFallSpeed * n.holdTimer;
                    if (!n.holdReleased) {
                        n.holdFxTimer += deltaTime;
                        if (n.holdFxTimer >= HOLD_FX_INTERVAL_SEC) {
                            n.holdFxTimer -= HOLD_FX_INTERVAL_SEC;
                            createHitEffect(lineCenterX, lineCenterY,
                                            1.0f, 0.9255f, 0.6235f, -1.0f,
                                            ls.rotate * (float)(M_PI / 180.0));
                        }
                    }
                    if (tailDist <= halfH + fallbackFallSpeed * HOLD_TAIL_GRACE && !n.holdFinished) {
                        n.holdReleased = true;
                        n.holdFinished = true;
                    }
                }
            } else {
                n.dist -= fallbackFallSpeed * deltaTime;
                if (n.dist - halfH <= 0.0f) {
                    n.active = false;
                    comboCount++;
                    playHitSound(n.type);
                    createHitEffect(lineCenterX, lineCenterY,
                                    1.0f, 0.9255f, 0.6235f, -1.0f,
                                    ls.rotate * (float)(M_PI / 180.0));
                }
            }

        }
    }

    if (chartState.chartLoaded) {
        size_t write = 0;
        for (int index : activeNoteIndices) {
            if (notes[index].active) activeNoteIndices[write++] = index;
        }
        activeNoteIndices.resize(write);
    }
}

void updateActiveNotePositions() {
    if (!chartState.chartLoaded) return;

    const RPETime currentTime =
        chartState.currentChart.secondsToTime(chartState.chartCurrentTime);
    const float currentBeat = currentTime.toFloat();

    for (int index : activeNoteIndices) {
        Note& note = notes[index];
        if (!note.active) continue;
        if (note.judgeLineIdx < 0 ||
            note.judgeLineIdx >= chartState.activeLineCount) continue;
        // bad 判定：位置冻结在判定时刻，不再随谱面时间下落
        if (note.positionFrozen) {
            note.dist = note.frozenDist;
            continue;
        }
        updateNotePositionImpl(note, currentBeat);
    }
}

void updateHitEffects(float deltaTime) {
    (void)deltaTime;
    const float currentTime = (float)chartState.chartCurrentTime;
    const float fxDuration = g_resourcePack.hitFxDuration;
    const int fxFrames = resourcePackFxFrames();
    const bool particlesEnabled = !g_resourcePack.hideParticles;
    size_t write = 0;
    const size_t activeCount = activeHitEffectIndices.size();
    for (size_t read = 0; read < activeCount; ++read) {
        const int index = activeHitEffectIndices[read];
        HitEffect& he = hitEffects[index];
        if (!he.active) continue;

        const float fxElapsed = currentTime - he.startTime;
        he.particleElapsed = std::max(0.0f, fxElapsed);
        he.particlesActive =
            particlesEnabled && fxElapsed >= 0.0f && fxElapsed < fxDuration;

        if (fxElapsed >= fxDuration && !he.particlesActive) {
            he.active = false;
            freeHitEffectIndices.push_back(index);
            continue;
        }

        if (fxElapsed >= 0.0f && fxElapsed < fxDuration) {
            he.frame = (int)((fxElapsed / fxDuration) * (float)fxFrames);
            if (he.frame >= fxFrames) he.frame = fxFrames - 1;
        }

        activeHitEffectIndices[write++] = index;
    }
    activeHitEffectIndices.resize(write);
}

void resetHitEffectTracking(int slotCount) {
    activeHitEffectIndices.clear();
    freeHitEffectIndices.clear();
    if (slotCount > 0) {
        activeHitEffectIndices.reserve((size_t)slotCount);
        freeHitEffectIndices.reserve((size_t)slotCount);
    }
    for (int i = slotCount - 1; i >= 0; --i) {
        freeHitEffectIndices.push_back(i);
    }
}

// ============================================================
// 投影与窗口
// ============================================================

void updateOrthoProjection() {
    float aspect = (float)windowWidth / (float)windowHeight;
    float refAspect = (float)REFERENCE_WIDTH / (float)REFERENCE_HEIGHT;
    float targetWorldHeight = WORLD_WIDTH / refAspect;
    // 演奏区宽高比封顶：比这更宽的屏幕左右出黑条
    // 上限可由清单 aspectRatio 覆盖（loadChartGame 写入），没写就是 config.h 的 16/9
    float playAspect = aspect < playfieldMaxAspect ? aspect : playfieldMaxAspect;
    float targetWorldWidth = targetWorldHeight * playAspect;
    orthoLeft   = -targetWorldWidth * 0.5f;
    orthoRight  =  targetWorldWidth * 0.5f;
    orthoBottom = -targetWorldHeight * 0.5f;
    orthoTop    =  targetWorldHeight * 0.5f;
    float fullWidth = targetWorldHeight * aspect;
    orthoLeftFull  = -fullWidth * 0.5f;
    orthoRightFull =  fullWidth * 0.5f;
    playfieldViewportW = (int)((float)windowHeight * playAspect + 0.5f);
    if (playfieldViewportW > windowWidth) playfieldViewportW = windowWidth;
    if (playfieldViewportW < 1) playfieldViewportW = 1;
    playfieldViewportX = (windowWidth - playfieldViewportW) / 2;
    pixelsToWorldX = (orthoRight - orthoLeft) / (float)playfieldViewportW;
    pixelsToWorldY = (orthoTop - orthoBottom) / (float)windowHeight;
    updateUIScale();
}

void framebufferSizeCallback(GLFWwindow* window, int width, int height) {
    (void)window;
    float prevScale = uiScale;
    windowWidth = width;
    windowHeight = height;
    glViewport(0, 0, width, height);
    updateOrthoProjection();

    if (uiScale != prevScale) {
        rebuildFontAtlases();
    }
}

// ============================================================
// 暂停功能
// ============================================================

void pauseGame() {
    if (pauseState != PAUSE_NONE) return;
    pauseState = PAUSE_PAUSED;
    chartTimeBeforePause = chartState.chartCurrentTime;
    suspendBlockAudio();          // 暂停隐藏 hover 并让滤波立即复位
    if (bgmSoundInitialized) ma_sound_stop(&bgmSound);
    stopHitSoundVoices();

    // 重新同步时间基准
    chartState.chartStartTime = glfwGetTime() - (double)chartState.chartCurrentTime;

    accumulator = 0.0;

    ma_sound_seek_to_pcm_frame(&pauseSound, 0);
    ma_sound_set_volume(&pauseSound, sfxVolume);
    ma_sound_start(&pauseSound);
}

void resumeGame() {
    if (pauseState != PAUSE_PAUSED) return;
    pauseState = PAUSE_NONE;
    ma_sound_stop(&pauseSound);     
    startChartAudio(chartState.chartCurrentTime);
}

void resumeWithCountdown() {
    if (pauseState != PAUSE_PAUSED) return;
    countdownStartBlurAmount = pauseBlurAmount;
    pauseState = PAUSE_COUNTDOWN;
    countdownNumber = 3;
    countdownStartTime = glfwGetTime();
    ma_sound_stop(&pauseSound);     // 倒计时期间停止暂停音效
}

void togglePause() {
    double now = glfwGetTime();

    if (now - lastPauseClickTime < PAUSE_DOUBLE_CLICK_SEC) {
        if (pauseState == PAUSE_NONE) {
            pauseGame();
        }
        lastPauseClickTime = 0;
    } else {
        lastPauseClickTime = now;
    }
}

void updatePause(float deltaTime) {
    const float PAUSE_FADE_IN_DURATION = 0.15f;
    const float PAUSE_FADE_SPEED = 1.0f / PAUSE_FADE_IN_DURATION;

    // 暂停时的目标值（与原来保持一致）
    const float PAUSE_OVERLAY_TARGET = 0.70f;
    const float PAUSE_BLUR_TARGET    = 1.00f;

    // 倒计时总时长（与 countdownNumber 从 3 递减到 0 一致）
    const float COUNTDOWN_DURATION = 3.0f;

    if (pauseState == PAUSE_PAUSED) {
        // ---- 进入暂停：遮罩 / 模糊逐渐升到目标值 ----
        float oStep = PAUSE_FADE_SPEED * PAUSE_OVERLAY_TARGET * deltaTime;
        if (pauseOverlayAlpha < PAUSE_OVERLAY_TARGET)
            pauseOverlayAlpha = std::min(pauseOverlayAlpha + oStep, PAUSE_OVERLAY_TARGET);

        float bStep = PAUSE_FADE_SPEED * PAUSE_BLUR_TARGET * deltaTime;
        if (pauseBlurAmount < PAUSE_BLUR_TARGET)
            pauseBlurAmount = std::min(pauseBlurAmount + bStep, PAUSE_BLUR_TARGET);
    }
    else if (pauseState == PAUSE_COUNTDOWN) {
        // ---- 倒计时中：整段时间里持续变亮、变清晰 ----
        double elapsed = glfwGetTime() - countdownStartTime;

        // 更新显示数字
        int newCountdown = 3 - (int)elapsed;
        if (newCountdown != countdownNumber) countdownNumber = newCountdown;

        // 遮罩和截图模糊共用倒计时进度
        float t = (float)(elapsed / (double)COUNTDOWN_DURATION);
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        float remain = 1.0f - t;

        pauseOverlayAlpha = PAUSE_OVERLAY_TARGET * remain;   // 0.70 → 0
        pauseBlurAmount = countdownStartBlurAmount * remain;

        // 倒计时结束
        if (countdownNumber <= 0) {
            pauseState = PAUSE_NONE;
            startChartAudio(chartState.chartCurrentTime);

            // 兜底再同步一次，确保倒计时的 3 秒也不会被算进谱面时间
            chartState.chartStartTime = glfwGetTime() - (double)chartState.chartCurrentTime;
            accumulator = 0.0;

            pauseOverlayAlpha = 0.0f;
            pauseBlurAmount   = 0.0f;
        }
    }
    else {
        // ---- PAUSE_NONE：任何残留值继续衰减到 0（例如被外部直接切回） ----
        // 调试钩子：PHI_AUTOPAUSE_T=<谱面秒数>，到点自动进暂停。
        // 暂停模糊的降采样快照只能靠它做无人值守回归截图。
        static const double autoPauseAt = [] {
            const char* s = getenv("PHI_AUTOPAUSE_T");
            return s ? atof(s) : -1.0;
        }();
        if (autoPauseAt >= 0.0 && chartState.chartCurrentTime >= autoPauseAt) {
            pauseGame();
        }
        float oStep = PAUSE_FADE_SPEED * PAUSE_OVERLAY_TARGET * deltaTime;
        if (pauseOverlayAlpha > 0.0f)
            pauseOverlayAlpha = std::max(pauseOverlayAlpha - oStep, 0.0f);

        float bStep = PAUSE_FADE_SPEED * PAUSE_BLUR_TARGET * deltaTime;
        if (pauseBlurAmount > 0.0f)
            pauseBlurAmount = std::max(pauseBlurAmount - bStep, 0.0f);
    }
}
