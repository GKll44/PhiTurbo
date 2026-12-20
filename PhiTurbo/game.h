#pragma once

#include "platform/platform_defs.h"
#include "gfx/gl_ff.h"

#if PHI_PLATFORM_MOBILE
#  include "platform/glfw_compat.h"
#else
#  include <GLFW/glfw3.h>
#endif

#include "config.h"
#include "chart_parser.h"

#include <vector>

// miniaudio 前向声明
struct ma_engine;
struct ma_sound;

// ============================================================
// 枚举定义
// ============================================================

enum PauseState {
    PAUSE_NONE,
    PAUSE_PAUSED,
    PAUSE_COUNTDOWN
};

// ============================================================
// 判定类型
// ============================================================

enum JudgeType {
    JUDGE_PERFECT = 0,
    JUDGE_GOOD,
    JUDGE_BAD,
    JUDGE_MISS,
    // Perfect+（大 P）：比 Perfect 更严格，计分/准确率与 Perfect 同权。
    // 追加在末尾，保持既有 0..=3 的下标语义不变。
    JUDGE_PERFECT_PLUS,
    JUDGE_COUNT
};

// ============================================================
// 结构定义
// ============================================================

struct Note {
    float dist;
    bool  active;
    int   type;
    float speed;
    float alpha;
    float holdDuration;
    float holdEndBeat;
    float holdTimer;
    bool  holdStarted;
    bool  holdReleased;
    float holdFxTimer;
    int   holdPulseCount;      // hold 中段脉冲计数（用于精确定位特效锚点）
    bool  headJudged;
    bool  isMulti;
    bool  headPerfect;
    // hold 头判按下时的真实偏移（秒），按住结束后随结果一起提交。
    float headOffset = 0.0f;
    JudgeType holdHeadJudge;
    bool  holdFinished;
    bool  manualPreJudged = false;
    float manualHoldUpTime = 0.0f;

    // ---- 判定后视觉状态（miss/bad 淡出、good 特效、hold miss 半透明）----
    JudgeType judgeResult = JUDGE_PERFECT;  // 该音符最终判定结果
    bool  judgedVisual = false;             // 已进入判定后视觉阶段（淡出/染色）
    float judgeFadeTimer = 0.0f;            // 淡出已进行时长（秒）
    float judgeFadeDuration = 0.0f;         // 淡出总时长（秒）
    bool  positionFrozen = false;           // bad：位置冻结（停在判定位置）
    float frozenDist = 0.0f;                // bad：冻结时的 dist
    bool  holdMissGhost = false;            // hold miss：半透明继续下落

    float chartTime;
    float chartBeat;
    float speedIntegralToNote;
    float holdSpeedIntegralToEnd;
    float activationPosX;
    float activationSize;
    float activationYOffset;
    float renderAlpha;
    float renderSkewAngle;
    float rpePosX;
    float rpeYOffset;
    float sizeScale;
    float judgeArea = 1.0f;
    // RPE note 级渲染参数：tint 是顶点色乘法，tintHitEffects 覆盖打击特效色，
    // visibleTime 驱动淡入（默认 999999 = 全程可见）
    float tintR = 1.0f, tintG = 1.0f, tintB = 1.0f;
    float fxR = 1.0f, fxG = 0.9255f, fxB = 0.6235f;
    float visibleTime = 999999.0f;
    bool  above;
    int   judgeLineIdx;
    bool  hitSoundHandled;
};

struct Particle {
    float startX, startY;   // 发射起点
    float deltaX, deltaY;   // 整个生命周期内的总位移
    float baseSize;
};

struct HitEffect {
    bool   active = false;
    bool   particlesActive = false;
    float  startTime = 0.0f;      // 语义 = chartCurrentTime 域下的"音符命中时刻"
    float  particleElapsed = 0.0f;
    int    frame = 0;
    float  x = 0.0f, y = 0.0f;
    float  rotation = 0.0f;       // 弧度；资源包 hitFxRotate 时跟随判定线
    float  colorR = 1.0f;
    float  colorG = 0.9255f;
    float  colorB = 0.6235f;
    Particle particles[PARTICLES_PER_HIT];
};

struct CharInfo {
    float u0, v0, u1, v1;
    float x0, y0, x1, y1;
    float advance;
};

struct UTF8CharInfo {
    float u0, v0, u1, v1;
    float x0, y0, x1, y1;
    float advance;
    int codepoint;
};

// ============================================================
// 判定线渲染状态
// ============================================================

struct JudgeLineRenderState {
    float moveX = 0.0f;
    float moveY = 0.0f;
    float rotate = 0.0f;
    float alpha = 1.0f;
    float colorR = 255.0f;
    float colorG = 236.0f;
    float colorB = 159.0f;
    float lineDirX = 1.0f;
    float lineDirY = 0.0f;
    float lineNormalX = 0.0f;
    float lineNormalY = 1.0f;
    float waveOffsetX = 0.0f;
    float waveOffsetY = 0.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float incline = 0.0f;
    std::string currentText;
    float textAlpha = 1.0f;
    float speed = 10.0f;
};

// ============================================================
// BlockArea（噪域）渲染状态（Phigros 4.0.0+）
// ============================================================

struct BlockAreaRenderState {
    float centerX = 0.0f;
    float centerY = 0.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float rotation = 0.0f;   // 度
    float alpha = 0.0f;      // 0→1
    bool  isActive = false;  // 当前是否处于 Active 区间（决定用红还是浅红）
};

// ============================================================
// 谱面游戏状态
// ============================================================

struct ChartGameState {
    Chart currentChart;
    bool chartLoaded = false;
    bool hasBgmAudio = false;
    float musicDuration = 0.0f;
    double chartStartTime = 0.0;
    double chartCurrentTime = 0.0;
    int noteCount = 0;
    int totalNotes = 0;
    int scoringEvents = 0;
    float baseScore = 0.0f;
    int baseScoreInt = 0;
    int scoreRemainder = 0;
    int remainderGiven = 0;
    int judgedEvents = 0;
    std::vector<JudgeLineRenderState> lineStates;
    int activeLineCount = 0;

    // BlockArea（噪域）运行时状态 —— 每帧根据 chartCurrentTime 评估
    std::vector<BlockAreaRenderState> blockAreaStates;

    float maxAllowedBeat = 0.0f;
    bool  officialFormat = false;   // PGR / PE 官谱：音符不得跨到判定线对面显示
};

// ============================================================
// 结算数据
// ============================================================

// 手打判定的附加统计，口径与 prpr/src/judge.rs 的 JudgeInner 对齐。
// judgeCounts / comboCount / maxCombo / score 仍是全局主状态，这里只放缺失的部分。
struct ManualJudgeTiming {
    std::vector<float> offsets;     // 所有非 Miss 的真实偏差（秒）
    std::vector<float> goodDiffs;   // 仅 Good，用于结算的 Early/Late 计数
    unsigned hist[MANUAL_HIST_BUCKETS] = {};  // -200ms .. +200ms
    int earlyKind[JUDGE_COUNT] = {};
    int lateKind[JUDGE_COUNT] = {};
    float hp = 1.0f;                // 血条 0..=1
    float hpAmount = 1.0f;          // 扣血倍率
    float hpScale = 1.0f;           // 回血/扣血总体倍率

    void reset() {
        offsets.clear();
        goodDiffs.clear();
        for (int i = 0; i < MANUAL_HIST_BUCKETS; ++i) hist[i] = 0;
        for (int i = 0; i < JUDGE_COUNT; ++i) {
            earlyKind[i] = 0;
            lateKind[i] = 0;
        }
        hp = 1.0f;
        hpAmount = 1.0f;
        hpScale = 1.0f;
    }
};

extern ManualJudgeTiming manualJudgeTiming;

struct ResultData {
    int perfectCount = 0;   // Perfect + Perfect+（与判定条显示口径一致）
    int perfectPlusCount = 0;
    int goodCount = 0;
    int badCount = 0;
    int missCount = 0;
    int earlyCount = 0;
    int lateCount  = 0;
    int maxCombo = 0;
    int finalScore = 0;
    int numOfNotes = 0;
    float accuracy = 0.0f;
    // 计分协议口径的 RMS 偏差（秒）：含 250ms 的 Miss，自动判定记为 0。
    float std = 0.0f;
    // 所有有效命中的平均偏差（秒），负=偏早，正=偏晚。
    float mean = 0.0f;
    std::string songName;
    std::string levelText;
    std::string composer;
    bool isNewRecord = false;
};

// ============================================================
// 全局变量 extern 声明
// ============================================================

extern int windowWidth;
extern int windowHeight;

extern float orthoLeft, orthoRight, orthoBottom, orthoTop;
// 曲绘专用：整窗的水平范围，演奏区被宽高比上限收窄时它不变
extern float orthoLeftFull, orthoRightFull;
// 演奏区在窗口里的像素矩形，左右黑条就在它两侧
extern int playfieldViewportX, playfieldViewportW;
extern float pixelsToWorldX;
extern float pixelsToWorldY;

extern float uiScale;

extern GLuint texTap;
extern GLuint texDrag;
extern GLuint texFlick;
extern GLuint texHold;
extern GLuint texTapMH;
extern GLuint texDragMH;
extern GLuint texFlickMH;
extern GLuint texHoldMH;
extern GLuint hitFxTexture;
extern GLuint texPause;
extern GLuint bgTexture;
extern GLuint texBack;
extern GLuint texRestart;
extern GLuint texResume;
extern GLuint texProceed;

extern int texBackW, texBackH;
extern int texRestartW, texRestartH;
extern int texResumeW, texResumeH;
extern int texTapW, texTapH;
extern int texDragW, texDragH;
extern int texFlickW, texFlickH;
extern int texHoldW, texHoldH;
extern int texTapMHW, texTapMHH;
extern int texDragMHW, texDragMHH;
extern int texFlickMHW, texFlickMHH;
extern int texHoldMHW, texHoldMHH;

extern float lineAngleRad;
extern float lineDirX, lineDirY;
extern float lineNormalX, lineNormalY;
extern float lineWaveOffsetX;
extern float lineWaveOffsetY;

extern std::vector<Note> notes;
extern std::vector<int> activeNoteIndices;
extern std::vector<int> activeHitEffectIndices;
extern std::vector<HitEffect> hitEffects;

extern ma_engine audioEngine;
extern ma_sound bgmSound;
extern bool bgmSoundInitialized;
extern ma_sound tapSound;
extern ma_sound dragSound;
extern ma_sound flickSound;
extern ma_sound pauseSound;    // 新增
extern ma_sound endingSound;   // 新增
extern bool endingSoundInitialized;

extern GLuint fontTexture;
extern CharInfo fontChars[128];
extern float fontScale;

extern int comboCount;
extern int score;
extern int maxCombo;

extern int judgeCounts[JUDGE_COUNT];
extern int earlyCount;
extern int lateCount;
extern ResultData resultData;

extern double accumulator;

extern ChartGameState chartState;

extern PauseState pauseState;
extern double pauseStartTime;
extern double lastPauseClickTime;
extern int countdownNumber;
extern double countdownStartTime;
extern float chartTimeBeforePause;
extern float pauseOverlayAlpha;   // 0 → 0.70 (暂停) / 0.50 (倒计时)
extern float pauseBlurAmount;

// ============================================================
// 结束过渡效果
extern float uiGlobalAlpha;        // UI 元素全局 alpha（1.0 = 完全不透明）
extern float backgroundDimAlpha;   // 背景变暗层 alpha（动画中的实时值）

// 清单可覆盖的渲染参数（loadChartGame 按谱面写入，0/-1 用引擎默认）
//   对应 info.yml 的 backgroundDim / aspectRatio / lineLength，
//   即 config.h 的 0.35、PLAYFIELD_MAX_ASPECT、LINE_LENGTH_PX 的运行时副本。
extern float backgroundDimBase;    // 静止暗度：入场/结算动画都在它和 0 之间插值
extern float playfieldMaxAspect;   // 演奏区宽高比上限
extern float lineLengthPx;         // 判定线全长（参考分辨率像素）

// ============================================================
// 全屏黑场遮罩（结算 → 重开 的淡出淡入）
// ============================================================
extern float screenFadeAlpha;      // 0 = 无遮罩，1 = 全黑（定义在 game.cpp）

// ============================================================
// 谱面开场：UI 入场动画
// ============================================================
extern bool  chartIntroActive;     // true = 入场动画进行中
extern float chartIntroProgress;   // 0 → 1（1 = UI 已就位）
extern float judgeLineAnimationScaleX; // 判定线世界坐标 X 轴折叠缩放

void beginChartIntro();            // 进入游戏时调用：UI 从零开始入场
void updateChartIntro();           // 入场期间每帧调用；进度到 1 时自动结束入场
void startChartAudio(double chartTime);

// ============================================================
// 工具函数
// ============================================================

extern int bgTextureW;
extern int bgTextureH;

float pxToWorldX(float px);
float pxToWorldY(float px);
// Note 自适应尺寸：以"当前演奏区实际世界宽"为基准，而不是固定的 WORLD_WIDTH
// 或 windowWidth。参考分辨率（800x600）下与旧值完全一致，宽高用同一比例，
// 竖屏 / 超宽屏上音符相对演奏区的占比恒定，判定与渲染共用这两个 helper。
float noteHalfWidthWorld();
float noteHalfHeightWorld();
// 打击特效 / 粒子自适应尺寸：与 Note 一样以演奏区真实世界宽为唯一基准。
// 返回 (orthoRight - orthoLeft) / WORLD_WIDTH，参考分辨率（800x600）下 = 1.0，
// 与旧的高度基准实现逐位一致；竖屏演奏区变窄时特效与粒子按同一比例缩小。
float hitFxWorldScale();
float ppsToWorldSpeedY(float pps);
float randomFloat(float min, float max);
float easeOut(float t);
void updateLineVectors();
void getLineWaveOffsets(double time, float& outX, float& outY);
int randomNoteType();

void updateUIScale();
float scaled(float pxValue);

// ============================================================
// 音频
// ============================================================

// 开始界面音量滑动条：0 = 静音，1 = 原始音量
//   musicVolume → bgmSound / endingSound（立刻生效）
//   sfxVolume   → 打击音 / 暂停音（在每次发声时读取）
extern float musicVolume;
extern float sfxVolume;

bool initAudio();
bool isAudioFinished();
void cleanupAudio();
void playHitSound(int noteType);
void applyMusicVolume();

// ============================================================
// 噪域（BlockArea）输入屏蔽 / 触碰特效 / BGM 低通滤波
//   对应官方 JudgeControl.TryGetBlockingBlock（奇偶规则 + inset 内缩）
//   与 ProgressControl / LevelControl 的 1500Hz 低通滤波。
// ============================================================

struct BlockTouchPoint {
    float x = 0.0f, y = 0.0f;   // 演奏区世界坐标
    float scale = 0.0f;          // 0→1 出现 / 消失缩放（官方 0.1s Show/Hide）
};

// 当前帧被噪域挡住的触点（含松开后渐隐的槽位），供 Active 层 hover 特效使用
const std::vector<BlockTouchPoint>& getBlockTouchPoints();
// 当前是否有生效的被挡触点（供 BGM 低通滤波使用，不含渐隐槽位）
bool hasActiveBlockedTouch();
// 每帧刷新：噪域几何判定 + 手指生命周期 + 触点 show/hide
void updateBlockTouchInput(float deltaTime);

// BGM 低通滤波：touching 为 true 时启用 1500Hz 滤高频，false 时恢复全频段
void syncBlockAudio(bool touching, float deltaTime);
void suspendBlockAudio();
void onBgmSoundReplaced();   // bgmSound 被 uninit / 重建之前调用
void shutdownBlockAudio();   // 音频引擎卸载之前调用

// ============================================================
// 开始界面勾选框设置
// ============================================================
//   apFcIndicator → 判定线 AP/FC 染色（关闭后判定线不再变黄/变蓝）
//   doubleHint    → 双押 note 使用 _mh 贴图
extern bool apFcIndicator;
extern bool doubleHint;

// ============================================================
// 玩家信息（名字 / 课堂模式等级 / RKS / 头像；由开始界面的玩家信息面板写入）
// ============================================================
//   classModeLevel：0 = 关闭，最多两位数 1..99
//   playerRks     ：0 .. 16.0
extern std::string playerName;
extern int         classModeLevel;
extern float       playerRks;
extern std::string playerAvatarPath;
extern GLuint      playerAvatarTexture;
extern int         playerAvatarW;
extern int         playerAvatarH;

// 换头像：加载成功才替换旧贴图，失败保持原样并返回 false
bool setPlayerAvatar(const std::string& path);

// ============================================================
// Note 系统
// ============================================================

void initNotes(int reserveCount = 256);
int findInactiveNote();
void spawnNote();
void updateNotes(float deltaTime);
void updateActiveNotePositions();
void setManualCursorPosition(float screenX, float screenYFromTop);
void setManualInputDown(bool down);
// 多指判定：每个平台指针独立占一个槽位，id 由 platform 层给
void setManualPointerDown(int pointerId, float screenX, float screenYFromTop);
void setManualPointerMove(int pointerId, float screenX, float screenYFromTop);
void setManualPointerUp(int pointerId);
void addManualJudge(JudgeType type);
void resetManualJudgmentState();
void updateManualJudgments(float deltaTime);
void getNoteHitPosition(const Note& note, float hitTime,
                        float& outX, float& outY, float* outRotationDeg = nullptr);
void updateHoldHitFx(Note& note, float deltaTime, float beatToSec);

// hitTime < 0 时回退到 chartCurrentTime（用于无谱面 fallback 分支）
// rotationRad 只在资源包 hitFxRotate 开启时参与绘制
void createHitEffect(float x, float y,
                     float r = 1.0f, float g = 0.9255f, float b = 0.6235f,
                     float hitTime = -1.0f, float rotationRad = 0.0f);
void updateHitEffects(float deltaTime);
void resetHitEffectTracking(int slotCount);

// 切换资源包后重载打击音 / 结算音乐（会重建全部 hit-sound voice）
void reloadResourcePackSounds();

// ============================================================
// 谱面功能
// ============================================================

bool loadChartGame(const Chart& chart);
void updateChartGame(float deltaTime);
void updateNoteActivation();
float getCurrentHoldSpeedIntegral(int judgeLineIdx);
void resetNoteActivation();
void resetChartGame();
float rpeToWorldX(float rpeX);
float rpeToWorldY(float rpeY);

// ============================================================
// 结算相关
// ============================================================

void resetJudgeCounts();
// 唯一判定入口：更新计数/连击/分数/偏差统计/血条。
// recordOffset=false 用于自动判定（Drag/Flick/自动播放）等没有真实计时的情形。
void commitJudge(JudgeType type, float offset = 0.0f, bool recordOffset = true);
// 兼容旧调用：不带偏差的结算，等价于 commitJudge(type, 0.0f, false)。
void addJudge(JudgeType type);
// 与 judge.rs 的 accuracy()/score()/real_time_accuracy() 同口径。
float manualAccuracy();
float manualRealTimeAccuracy();
int   manualScore(bool noComboScore = false);
void calculateResult();
bool isChartFinished();

// ============================================================
// 投影与窗口
// ============================================================

void updateOrthoProjection();
void framebufferSizeCallback(GLFWwindow* window, int width, int height);

// ============================================================
// 暂停功能
// ============================================================

void togglePause();
void resumeWithCountdown();
void updatePause(float deltaTime);
void pauseGame();
void resumeGame();
