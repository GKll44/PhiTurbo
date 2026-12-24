#pragma once

#include <vector>
#include <string>
#include <algorithm>
#include <cstdio>
#include <cstdint>
#include "easing.h"


// 大文件统一处理
static const int64_t MAX_CHART_FILE_SIZE_BYTES = (int64_t)2 * 1024 * 1024 * 1024;

#ifdef _WIN32
    #include <io.h>
    #define PHI_FSEEK64(fp, off, whence) _fseeki64((fp), (off), (whence))
    #define PHI_FTELL64(fp)              _ftelli64(fp)
#else
    #define PHI_FSEEK64(fp, off, whence) fseeko((fp), (off), (whence))
    #define PHI_FTELL64(fp)              ftello(fp)
#endif

// RPE 时间格式 [beat, numerator, denominator]
struct RPETime {
    int beat = 0;
    int numerator = 0;
    int denominator = 1;

    float toFloat() const;
    bool operator<(const RPETime& other) const;
    bool operator<=(const RPETime& other) const;
    bool operator>(const RPETime& other) const;
    bool operator>=(const RPETime& other) const;
    bool operator==(const RPETime& other) const;
};

// 判定线事件
struct LineEvent {
    RPETime startTime;
    RPETime endTime;
    float startValue = 0.0f;
    float endValue = 0.0f;
    int easingType = 1;
    TweenSpec tw;          // 解析期算好：支持取段子段与 bezier

    float evaluate(const RPETime& t) const;
    float evaluateAt(float timef) const;
};

// 颜色事件
struct ColorEvent {
    RPETime startTime;
    RPETime endTime;
    float startR = 255, startG = 255, startB = 255;
    float endR = 255, endG = 255, endB = 255;
    int easingType = 1;
    TweenSpec tw;

    void evaluate(const RPETime& t, float& r, float& g, float& b) const;
    void evaluateAt(float timef, float& r, float& g, float& b) const;
};

// 文字事件（textEvents）
struct TextEvent {
    RPETime startTime;
    RPETime endTime;
    std::string startText;
    std::string endText;
    int easingType = 1;
    TweenSpec tw;
};

// 文字关键帧轨

struct TextKeyframe {
    float       time = 0.0f;
    std::string value;
    TweenSpec   tw;
    bool        hold = false;   // true = 出段是间隙（值保持不变）
};

struct TextTracker {
    int         currentIdx = -1;
    float       cachedStart = 0.0f;
    float       cachedEnd = 0.0f;
    bool        hasValue = false;
    std::string currentValue;

    void update(const std::vector<TextKeyframe>& keys, float timef);
    void reset();
};

// ---- UTF-8 码点工具（字节级 substr 会把多字节字符切坏）----
int         utf8Len(const std::string& s);
std::string utf8Slice(const std::string& s, int from, int count);

// ---- 字符串插值 ----
std::string tweenText(const std::string& x, const std::string& y, float t);

// Note 控制事件
struct NoteControlEvent {
    float value = 1.0f;
    int easing = 1;
    float x = 0.0f;
};

// 音符
struct ChartNote {
    int type = 1;           // 1=tap, 2=hold, 3=flick, 4=drag (RPE格式)
    RPETime startTime;
    RPETime endTime;
    float positionX = 0.0f;
    float speed = 1.0f;
    float size = 1.0f;
    float alpha = 255.0f;
    float yOffset = 0.0f;
    bool above = true;
    bool isFake = false;

    float visibleTime = 999999.0f;
    std::string hitsound;          // 自定义打击音文件；flick/tap/drag.mp3 是引擎音效别名
    float judgeArea = 1.0f;        // 判定区域宽度倍率

    bool  hasTint = false;         // tint（早期版本叫 color）
    float tint[3] = { 255.0f, 255.0f, 255.0f };
    bool  hasTintHitFx = false;    // tintHitEffects：给了就覆盖 Perfect/Good 特效色
    float tintHitFx[3] = { 255.0f, 236.0f, 159.0f };

    int toInternalType() const;
};

// BlockArea（噪域，Phigros 4.0.1 官谱新增字段）

// ---- rotateEvents：旋转事件 ----
struct BlockAreaRotateEvent {
    float time = 0.0f;         // 秒
    int   easingType = 0;      // 官方缓动类型（0-14）
    float anchorX = 0.5f;      // 归一化锚点 [0,1]
    float anchorY = 0.5f;
    float rotation = 0.0f;     // 目标旋转角度（度）
};

// ---- moveEvents：移动事件 ----
struct BlockAreaMoveEvent {
    float time = 0.0f;         // 秒
    int   easingTypeX = 0;
    int   easingTypeY = 0;
    float endX = 0.0f;         // 目标位置（相对渲染范围的归一化坐标 [0,1]）
    float endY = 0.0f;
};

// ---- scaleEvents：缩放事件 ----
struct BlockAreaScaleEvent {
    float time = 0.0f;         // 秒
    int   easingTypeX = 0;
    int   easingTypeY = 0;
    float anchorX = 0.5f;      // 缩放中心（归一化 [0,1]）
    float anchorY = 0.5f;
    float scaleX = 1.0f;       // 目标缩放倍率
    float scaleY = 1.0f;
};

struct BlockArea {
    // 百分比坐标（归一化 [0,1]，相对谱面渲染范围左下角）
    float topRightX = 1.0f, topRightY = 1.0f;
    float bottomLeftX = 0.0f, bottomLeftY = 0.0f;

    // 时序（秒）
    float appearTime = 0.0f;
    float enableTime = 0.0f;
    float disableTime = 0.0f;
    float disappearTime = 0.0f;

    // 是否为减法块
    bool isSubtract = false;

    // true = 事件里的 easingType 是 RPE easing id（1-29，applyEasing）
    // false = 官方 BlockArea easing id（0-14，evaluateOfficialEase）
    bool useRpeEasing = false;

    std::vector<BlockAreaRotateEvent> rotateEvents;
    std::vector<BlockAreaMoveEvent>   moveEvents;
    std::vector<BlockAreaScaleEvent>  scaleEvents;
};

// Extra

struct ExtraKeyframe {
    double    time = 0.0;                 
    float     value[4] = {0.0f,0.0f,0.0f,0.0f};
    TweenSpec tw;                          
};

struct ExtraAnim {
    int  kind = 1;                      
    bool fixed = false;
    float fixedValue[4] = {0.0f,0.0f,0.0f,0.0f};
    std::vector<ExtraKeyframe> keyframes;

    void eval(double timeSec, float* out) const;
};

struct ChartEffect {
    double startSec = 0.0, endSec = 0.0;    
    bool   global = false;                  // true = 覆盖整屏宽高比，false = 只覆盖演奏区
    std::string shader;                     // 预设名或 "/xxx.glsl"，仅日志用
    std::string fileSource;                 // 非空 = 已从谱面包读到的自定义着色器正文
    std::vector<std::pair<std::string, ExtraAnim>> vars;
};

struct ChartExtra {
    std::vector<std::pair<double,double>> bpm;   
    std::vector<ChartEffect> effects;

    double timeToSeconds(const RPETime& t) const;
    bool active() const { return !effects.empty(); }
};

// 增量式事件查询器
template<typename T>
struct EventTracker {
    int currentIdx = -1;
    float currentValue = 0.0f;
    float cachedStart = 0.0f;
    float cachedEnd = 0.0f;
    bool hasValue = false;

    float update(const std::vector<T>& events, float timef, float defaultVal);
    void reset();
};

struct ColorEventTracker {
    int currentIdx = -1;
    float currentR = 255.0f, currentG = 255.0f, currentB = 255.0f;
    float cachedStart = 0.0f;
    float cachedEnd = 0.0f;
    bool hasValue = false;

    void update(const std::vector<ColorEvent>& events, float timef);
    void reset();
};

// 判定线
struct Chart;          // 流速积分要按秒累加，需要 Chart 的 beat→秒 映射

struct JudgeLine {
    std::string name = "Untitled";
    std::string texturePath = "line.png";

    std::vector<LineEvent> moveXEvents;
    std::vector<LineEvent> moveYEvents;
    std::vector<LineEvent> rotateEvents;
    std::vector<LineEvent> alphaEvents;
    std::vector<LineEvent> speedEvents;

    std::vector<ColorEvent> colorEvents;
    std::vector<LineEvent> scaleXEvents;
    std::vector<LineEvent> scaleYEvents;
    std::vector<LineEvent> inclineEvents;
    std::vector<TextEvent> textEvents;

    std::vector<NoteControlEvent> posControl;
    std::vector<NoteControlEvent> sizeControl;
    std::vector<NoteControlEvent> skewControl;
    std::vector<NoteControlEvent> yControl;
    std::vector<NoteControlEvent> alphaControl;

    std::vector<ChartNote> notes;
    float bpmFactor = 1.0f;
    int zOrder = 0;
    int father = -1;
    int isCover = 1;
    bool isGif = false;
    float anchorX = 0.5f;
    float anchorY = 0.5f;

    int group = 0;
    std::string attachUI;
    // 163 版本才有；文档明确"若不存在此字段应视为 false"
    bool rotateWithFather = false;

    EventTracker<LineEvent> moveXTracker;
    EventTracker<LineEvent> moveYTracker;
    EventTracker<LineEvent> rotateTracker;
    EventTracker<LineEvent> alphaTracker;
    EventTracker<LineEvent> speedTracker;
    EventTracker<LineEvent> scaleXTracker;
    EventTracker<LineEvent> scaleYTracker;
    EventTracker<LineEvent> inclineTracker;
    ColorEventTracker colorTracker;

    std::vector<TextKeyframe> textKeys;   // 由 textEvents 编译而来
    TextTracker textTracker;

    // 线种类（finalizeStoryboard 里按 texturePath / textEvents 判定）
    bool isTextLine = false;
    bool isTextureLine = false;
    bool isMarkerTexture = false;

    void updateAllEvents(float timef);

    float getMoveX() const { return moveXTracker.currentValue; }
    float getMoveY() const { return moveYTracker.currentValue; }
    float getRotate() const { return rotateTracker.currentValue; }
    float getAlpha() const { return alphaTracker.currentValue; }
    float getSpeed() const { return speedTracker.currentValue; }
    // 返回值单位是"秒域积分"（∫v dt_seconds），调用方不要再乘当前 60/BPM
    float integralSpeed(float t1, float t2, const Chart& chart) const;
    float integralHoldSpeed(float t1, float t2, bool officialPgr, const Chart& chart) const;
    float getScaleX() const { return scaleXTracker.currentValue; }
    float getScaleY() const { return scaleYTracker.currentValue; }
    float getIncline() const { return inclineTracker.currentValue; }
    void getColor(float& r, float& g, float& b) const {
        r = colorTracker.currentR; g = colorTracker.currentG; b = colorTracker.currentB;
    }

    float getPosControl(float x) const;
    float getSizeControl(float x) const;
    float getSkewControl(float x) const;
    float getYControl(float x) const;
    float getAlphaControl(float x) const;

    void sortEvents();
    void resetTrackers();

    const std::string& getText() const { return textTracker.currentValue; }
    void buildTextKeys();
    void finalizeStoryboard();
};

// BPM 信息
struct BPMInfo {
    float bpm = 120.0f;
    RPETime startTime;
};

// 谱面元数据
struct ChartMeta {
    std::string name = "Unknown";
    std::string level = "?";
    std::string composer = "Unknown";
    std::string charter = "Unknown";
    std::string illustrator = "Unknown";
    int         difficulty = 0;
    std::string songPath;
    std::string backgroundPath;
    std::string chartPath;
    float duration = 0.0f;
    float offset = 0.0f;
    int rpeVersion = 160;

    std::string tip;
    float aspectRatio = 0.0f;
    float lineLength = 0.0f;
    float backgroundDim = -1.0f;
};

// 完整谱面
struct Chart {
    ChartMeta meta;
    std::vector<BPMInfo> bpmList;
    std::vector<JudgeLine> judgeLines;
    std::vector<BlockArea> blockAreas;   // 官方谱面 4.0.0+ 噪域
    ChartExtra extra;                    // extra.json 侧车：自带 BPM 时基 + 特效层

    bool officialFormat = false;

    float maxAllowedBeat = 0.0f;

    // beat→秒 的分段线性表，随 bpmList 在 sortAllEvents() 里重建。
    // 流速积分必须逐段按秒累加：按拍积分再统一乘"当前的 60/BPM"，
    // 在多 BPM 谱上最坏能错到 6 倍（本地 155 条 BPM 的谱实测 603%）。
    struct BpmSegment {
        float startBeat;      // 该段起始拍
        float secAtStart;     // 该起始拍对应的累积秒
        float secPerBeat;     // 该段的 秒/拍
    };
    std::vector<BpmSegment> bpmSegments;
    void rebuildBeatTimeMap();
    float beatToSeconds(float beat) const;

    float timeToSeconds(const RPETime& t) const;
    RPETime secondsToTime(float seconds) const;
    float getBPM(const RPETime& t) const;

    void sortAllEvents();
};

// 解析函数
bool parseChartFromFile(const std::string& jsonPath, Chart& outChart);
bool parseChartFromString(const std::string& jsonStr, Chart& outChart);
// 清单文件：按扩展名分派 info.txt（旧 PE 的 Key:Value）与 info.yml（Phira 的 YAML）
bool parseInfoFile(const std::string& infoPath, ChartMeta& outMeta);
bool parseInfoYmlFile(const std::string& ymlPath, ChartMeta& outMeta);
// 依次尝试 dir 内的 info.yml / Info.yml / info.yaml / info.txt / Info.txt
bool parsePackInfo(const std::string& dir, ChartMeta& outMeta);

bool parseChartAutoFromString(const std::string& jsonStr, Chart& outChart);
bool parseChartAutoFromFile(const std::string& jsonPath, Chart& outChart);

// extra.json
// chart 只在 extra.json 没写 bpm 时提供回退时基。
bool parseExtraFromString(const std::string& json, ChartExtra& out,
                          const std::string& rootDir, const Chart& chart);
bool parseExtraFromFile(const std::string& jsonPath, ChartExtra& out,
                        const std::string& rootDir, const Chart& chart);
